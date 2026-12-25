-- Runs inside a real REAPER (CI). Drives FIVE CLICK MIX the way a user does and writes results.
local dir = os.getenv("FCM_DIR"); local log = io.open(dir .. "/result.txt", "w"); local fails = 0
local function say(s) log:write(s .. "\n"); log:flush() end
local function check(ok, what, v) if not ok then fails = fails + 1 end; say((ok and "[PASS] " or "[FAIL] ") .. what .. "   " .. tostring(v == nil and "" or v)) end
local S = "FiveClickMix"
local function status() return reaper.GetExtState(S, "status") end
local function cmd(c) reaper.SetExtState(S, "command", c, false) end
local function name(t) local _, n = reaper.GetTrackName(t); return n end
local function find(n) for i = 0, reaper.CountTracks(0) - 1 do local t = reaper.GetTrack(0, i); if name(t) == n then return t end end end
local function render(file)
  reaper.GetSetProjectInfo_String(0, "RENDER_FILE", dir, true); reaper.GetSetProjectInfo_String(0, "RENDER_PATTERN", file, true); reaper.GetSetProjectInfo_String(0, "RENDER_FORMAT", "ZXZhdxgAAA==", true)
  reaper.GetSetProjectInfo(0, "RENDER_BOUNDSFLAG", 0, true); reaper.GetSetProjectInfo(0, "RENDER_STARTPOS", 0, true); reaper.GetSetProjectInfo(0, "RENDER_ENDPOS", 16, true); reaper.GetSetProjectInfo(0, "RENDER_SETTINGS", 0, true); reaper.GetSetProjectInfo(0, "RENDER_CHANNELS", 2, true); reaper.GetSetProjectInfo(0, "RENDER_SRATE", 48000, true); reaper.GetSetProjectInfo(0, "RENDER_TAILFLAG", 0, true)
  reaper.Main_OnCommand(42230, 0)
end
local steps, at, since = {}, 1, reaper.time_precise()
local function step(what, timeout, f) steps[#steps + 1] = { what = what, timeout = timeout, f = f } end
local mains = {}

step("build project", 30, function()
  say("REAPER " .. reaper.GetAppVersion()); reaper.GetSetProjectInfo(0, "PROJECT_SRATE", 48000, true); reaper.GetSetProjectInfo(0, "PROJECT_SRATE_USE", 1, true)
  for i, f in ipairs({ "a_kick", "b_snare", "c_bass", "d_gtr", "e_vox" }) do
    reaper.InsertTrackAtIndex(i - 1, false); local t = reaper.GetTrack(0, i - 1); reaper.GetSetMediaTrackInfo_String(t, "P_NAME", f:sub(3), true)
    local it = reaper.AddMediaItemToTrack(t); local tk = reaper.AddTakeToMediaItem(it); reaper.SetMediaItemTake_Source(tk, reaper.PCM_Source_CreateFromFile(dir .. "/" .. f .. ".wav")); reaper.SetMediaItemInfo_Value(it, "D_LENGTH", 16); reaper.SetMediaTrackInfo_Value(t, "D_VOL", 0.5 + 0.1 * i); reaper.SetMediaTrackInfo_Value(t, "D_PAN", (i - 3) * 0.3)
  end
  reaper.InsertTrackAtIndex(5, false); reaper.GetSetMediaTrackInfo_String(reaper.GetTrack(0, 5), "P_NAME", "empty", true)
  local fx = reaper.TrackFX_AddByName(reaper.GetTrack(0, 3), "VST3:FIVE CLICK MIX Strip (VFX Audio)", false, -1); check(fx >= 0, "latent effect on the guitar (delay-compensation test)", fx)
  local m = reaper.TrackFX_AddByName(reaper.GetMasterTrack(0), "VST3:FIVE CLICK MIX (VFX Audio)", false, -1); check(m >= 0, "FIVE CLICK MIX loads on the master, as in your project", m); return m >= 0 and true or "abort"
end)
step("wait", 60, function() return reaper.time_precise() - since > 3 end)
step("connect", 60, function(first)
  if first then cmd("connect") end; if not status():match("^5 tracks") then return false end
  local mix = find("FIVE CLICK MIX"); check(mix ~= nil, "mix track created"); check(reaper.GetTrackNumSends(mix, -1) == 5, "five tracks connected, empty one left out", reaper.GetTrackNumSends(mix, -1)); check(reaper.GetMediaTrackInfo_Value(mix, "I_NCHAN") == 64, "mix track has 64 channels"); local off = 0
  for i = 0, 4 do local t = reaper.GetTrack(0, i); if reaper.GetMediaTrackInfo_Value(t, "B_MAINSEND") == 0 then off = off + 1 end; mains[i] = reaper.GetMediaTrackInfo_Value(t, "D_VOL") end; check(off == 5, "tracks no longer play to the master twice", off); check(reaper.TrackFX_GetEnabled(reaper.GetMasterTrack(0), 0) == false, "the unused instance on the master is switched off")
  local ch = {}; for i = 0, 4 do ch[#ch + 1] = reaper.GetTrackSendInfo_Value(mix, -1, i, "I_DSTCHAN") end; say("       channels " .. table.concat(ch, " ")); return true
end)
step("audible before mixing", 120, function() render("before"); return true end)
step("run all steps", 400, function(first)
  if first then local ok, dev = reaper.GetAudioDeviceInfo("IDENT_OUT", ""); say("       audio device: " .. tostring(ok) .. " " .. tostring(dev)); cmd("run"); return false end
  if reaper.time_precise() - since > 5 and reaper.GetPlayState() ~= 0 and not seen then seen = true; check(true, "Analyze starts playback by itself", reaper.GetPlayPosition()) end
  if status() == "5 tracks, step 5, ready" then check(reaper.GetPlayState() == 0, "playback stopped after listening"); return true end; return false
end)
step("render the mix", 120, function() render("after"); return true end)
step("save and reopen", 90, function(first)
  if first then reaper.Main_SaveProjectEx(0, dir .. "/test.rpp", 0); reaper.SetExtState(S, "status", "", false); reaper.Main_openProject("noprompt:" .. dir .. "/test.rpp"); return false end
  if status() ~= "5 tracks, step 5, ready" then return false end; check(true, "saved project reopens with the mix and the connection", status()); return true
end)
step("render again", 120, function() render("reopened"); return true end)
step("disconnect", 60, function(first)
  if first then cmd("disconnect") end; if not status():match("^0 tracks") then return false end; local on, same = 0, 0; for i = 0, 4 do local t = reaper.GetTrack(0, i); if reaper.GetMediaTrackInfo_Value(t, "B_MAINSEND") == 1 and reaper.GetTrackNumSends(t, 0) == 0 then on = on + 1 end; if math.abs(reaper.GetMediaTrackInfo_Value(t, "D_VOL") - mains[i]) < 1e-9 then same = same + 1 end end
  check(on == 5, "Disconnect restores the routing", on); check(same == 5, "your faders were never touched", same); return true
end)
step("undo", 30, function(first) if first then reaper.Undo_DoUndo2(0) end; if not status():match("^5 tracks") then return false end; check(true, "REAPER undo re-connects", status()); return true end)

local first = true
local function loop()
  local s = steps[at]; if s == nil then say(fails == 0 and "ALL PASSED" or (fails .. " FAILED")); log:close(); os.execute("touch '" .. dir .. "/done'"); return end
  local ok, r = pcall(s.f, first); first = false
  if not ok then check(false, s.what .. " raised an error", r); r = "abort" end
  if r ~= true and r ~= "abort" and reaper.time_precise() - since > s.timeout then check(false, s.what .. " timed out", status()); r = "abort" end
  if r == "abort" then steps = {}; at = 1 elseif r == true then at = at + 1; first = true; since = reaper.time_precise(); say("  .. " .. s.what) end
  reaper.defer(loop)
end
reaper.defer(loop)
