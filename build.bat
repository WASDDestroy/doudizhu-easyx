@echo off
rem ===========================================================================
rem  ddz build wrapper -> delegates to build.ps1 (PS 5.1 & PS 7 compatible)
rem
rem  usage:
rem      build.bat                       release full build + unit tests
rem      build.bat all debug             debug full build (skips unit tests)
rem      build.bat server debug          build build\debug\ddz_server.exe only
rem      build.bat client debug          build build\debug\ddz_client.exe only
rem      build.bat console debug         build build\debug\ddz_console.exe only
rem      build.bat client release        build client + run full unit tests
rem      build.bat test [debug|release]  build and run unit tests
rem      build.bat clean [debug|release] remove build\ (or build\<variant>\)
rem
rem  NOTE: keep this file ASCII-only with CRLF line endings.
rem ===========================================================================
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0build.ps1" %*
exit /b %ERRORLEVEL%
