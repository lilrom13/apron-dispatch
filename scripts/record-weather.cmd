@echo off
rem Double-click before a flight: records the weather X-Plane flies in. Close with Ctrl+C.
title Apron Dispatch weather recorder
py -3 "%~dp0record-weather.py" %*
pause
