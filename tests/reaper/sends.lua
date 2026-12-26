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
local began, ended = false, false
local steps, at, since = {}, 1, reaper.time_precise()
local function step(what, timeout, f) steps[#steps + 1] = { what = what, timeout = timeout, f = f } end
local mains = {}

local mix
step("build project", 30, function()
  say("REAPER " .. reaper.GetAppVersion() .. ", routing API ignored"); reaper.GetSetProjectInfo(0, "PROJECT_SRATE", 48000, true); reaper.GetSetProjectInfo(0, "PROJECT_SRATE_USE", 1, true)
  for i, f in ipairs({ "a_kick", "b_snare", "c_bass", "d_gtr", "e_vox" }) do
    reaper.InsertTrackAtIndex(i - 1, false); local t = reaper.GetTrack(0, i - 1); reaper.GetSetMediaTrackInfo_String(t, "P_NAME", f:sub(3), true)
    local it = reaper.AddMediaItemToTrack(t); local tk = reaper.AddTakeToMediaItem(it); reaper.SetMediaItemTake_Source(tk, reaper.PCM_Source_CreateFromFile(dir .. "/" .. f .. ".wav")); reaper.SetMediaItemInfo_Value(it, "D_LENGTH", 16); reaper.SetMediaTrackInfo_Value(t, "D_VOL", 0.5 + 0.1 * i); reaper.SetMediaTrackInfo_Value(t, "D_PAN", (i - 3) * 0.3)
  end
  local fx = reaper.TrackFX_AddByName(reaper.GetTrack(0, 3), "VST3:FIVE CLICK MIX Strip (VFX Audio)", false, -1); check(fx >= 0, "latent effect before the Send on the guitar", fx)
  for i = 0, 4 do local n = reaper.TrackFX_AddByName(reaper.GetTrack(0, i), "VST3:FIVE CLICK MIX Send (VFX Audio)", false, -1); if n < 0 then check(false, "Send loads", i); return "abort" end end
  mix = reaper.TrackFX_AddByName(reaper.GetMasterTrack(0), "VST3:FIVE CLICK MIX (VFX Audio)", false, -1); check(mix >= 0, "FIVE CLICK MIX loads on the main output", mix); return mix >= 0 and true or "abort"
end)
step("tracks appear", 60, function() if not status():match("^5 tracks") then return false end; check(true, "five tracks connected through Sends", status()); return true end)
step("run all steps", 400, function(first)
  if first then cmd("run"); return false end
  if not began and reaper.time_precise() - since > 1 then began = true; reaper.SetEditCurPos(0, false, false); reaper.OnPlayButton() end
  if began and not ended and reaper.GetPlayPosition() > 15.5 then ended = true; reaper.OnStopButton() end
  if status() == "5 tracks, step 5, ready" then check(true, "listens while you play, then mixes", status()); return true end; return false
end)
step("render the mix", 120, function() render("after"); return true end)
local function param(v) local m = reaper.GetMasterTrack(0); for i = 0, reaper.TrackFX_GetNumParams(m, mix) - 1 do local _, n = reaper.TrackFX_GetParamName(m, mix, i, ""); if n == "Bypass" then reaper.TrackFX_SetParam(m, mix, i, v); return true end end return false end
step("raw tracks through the plug-in", 120, function() check(param(1), "the plug-in's own Bypass"); render("bypassed"); param(0); return true end)
step("switched off in the DAW", 120, function() reaper.TrackFX_SetEnabled(reaper.GetMasterTrack(0), mix, false); render("off"); reaper.TrackFX_SetEnabled(reaper.GetMasterTrack(0), mix, true); return true end)
step("save and reopen", 90, function(first)
  if first then reaper.Main_SaveProjectEx(0, dir .. "/test.rpp", 0); reaper.SetExtState(S, "status", "", false); reaper.Main_openProject("noprompt:" .. dir .. "/test.rpp"); return false end
  if status() ~= "5 tracks, step 5, ready" then return false end; check(true, "saved project reopens with the mix and the connection", status()); return true
end)
step("render again", 120, function() render("reopened"); return true end)
step("remove FIVE CLICK MIX", 60, function(first) if first then reaper.TrackFX_Delete(reaper.GetMasterTrack(0), 0); return false end; return reaper.time_precise() - since > 2 end)
step("render without it", 120, function() render("before"); return true end)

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
