#!/bin/sh
# Runs a window test on a virtual screen that has a window manager, like a real desktop.
exec xvfb-run -a -s "-screen 0 1600x1100x24" sh -c 'openbox >/dev/null 2>&1 & w=$!; sleep 1; "$@"; r=$?; kill $w; exit $r' sh "$@"
