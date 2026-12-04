@echo off
rem ===========================================================================
rem  ddz server build script  (no CMake, no make -- just g++)
rem
rem  usage:
rem      build.bat            build everything
rem      build.bat server     build server only
rem      build.bat clean      remove build\
rem
rem  Why no CMake: all sources are C-style with light headers. Full rebuild
rem  measures ~1-2 s (server) and ~4-5 s (client, pulls EasyX). That is less
rem  than the cost of making a teammate install and learn CMake.
rem  If the project ever outgrows this, only this file changes.
rem
rem  NOTE: keep this file ASCII-only with CRLF line endings. cmd.exe garbles
rem        UTF-8 Chinese comments and LF-only batch files.
rem ===========================================================================
setlocal
pushd "%~dp0"

set "CXX=g++.exe"
set "CC=gcc.exe"
set "WINDRES=windres.exe"
set "INC=-Iinclude -Isrc -Isrc\net -Isrc\server"
set "GUI_INC=-Isrc\gui -Isrc\gui\widgets"
set "BASE=-std=c++17 -O2 -Wall -Wextra -static-libgcc -static-libstdc++"
set "NET=-lws2_32"
set "GUI=-leasyxw -lgdi32 -lole32 -lwinmm"

rem ------------------------------------------------------------ source lists
rem  Add new .cpp files here. An explicit list is easier to audit than a glob:
rem  a missing file is obvious instead of silently not being compiled.
set "SRV_SRC=src\server\main.cpp src\server\room.cpp src\server\game.cpp src\net\tcp.cpp src\rules\combo.cpp src\rules\deck.cpp src\bot\simple_bot.cpp"
set "CON_SRC=demo\console_client\main.c"
set "GUI_SRC=src\gui\main.cpp src\gui\ui_common.cpp src\gui\display_monitor.cpp src\gui\sound.cpp src\gui\settings_store.cpp src\gui\scaffold_menu.cpp src\gui\scaffold_game.cpp src\gui\page_menu.cpp src\gui\page_settings.cpp src\gui\page_credits.cpp src\gui\page_game.cpp src\gui\widgets\widget_glow.cpp src\gui\widgets\widget_button.cpp src\gui\widgets\widget_slider.cpp src\gui\widgets\widget_checkbox.cpp src\gui\widgets\widget_textview.cpp src\gui\widgets\widget_dropdown.cpp src\gui\widgets\widget_card.cpp src\gui\widgets\widget_hand.cpp src\gui\widgets\widget_avatar.cpp src\gui\widgets\widget_timer.cpp"
set "GUI_EXTRA=src\server\room.cpp src\server\game.cpp src\bot\simple_bot.cpp"
set "SHARED_SRC=src\client\client.cpp src\client\lan_scan.cpp src\net\tcp.cpp src\rules\combo.cpp src\rules\deck.cpp"
set "TEST_SRC=tests\test_combo.cpp"
set "TEST_GAME_SRC=tests\test_game.cpp"
set "TEST_LAN_SRC=tests\test_lan_scan.cpp"
set "TEST_ASYNC_SRC=tests\test_async_connect.cpp"
set "TEST_REMATCH_SRC=tests\test_rematch.cpp"
set "TEST_DISPLAY_SRC=tests\test_display_monitor.cpp"

set "TARGET=%~1"
if "%TARGET%"=="" set "TARGET=all"

if /i "%TARGET%"=="clean" goto :clean
if /i "%TARGET%"=="all" goto :all
if /i "%TARGET%"=="server" goto :server
if /i "%TARGET%"=="test" goto :test
echo [build] unknown target: %TARGET%
echo         usage: build.bat [all^|server^|test^|clean]
popd
exit /b 2

:all
call :do_server
if errorlevel 1 goto :fail
call :do_test
if errorlevel 1 goto :fail
call :do_console
if errorlevel 1 goto :fail
call :do_gui
if errorlevel 1 goto :fail
echo [build] all targets OK
popd
exit /b 0

:server
call :do_server
if errorlevel 1 goto :fail
echo [build] server OK
popd
exit /b 0

:test
call :do_test
if errorlevel 1 goto :fail
echo [build] test OK
popd
exit /b 0

:do_test
if not exist build mkdir build
echo [build] c_compat.o  (public headers must compile as C99)
"%CC%" -std=c99 %INC% -Wall -c tests\c_compat.c -o build\c_compat.o
if errorlevel 1 exit /b 1
echo [build] test_combo.exe
"%CXX%" %BASE% %INC% -mconsole -o build\test_combo.exe %TEST_SRC% src\rules\combo.cpp
if errorlevel 1 exit /b 1
build\test_combo.exe
if errorlevel 1 exit /b 1
echo [build] test_game.exe
"%CXX%" %BASE% %INC% -mconsole -o build\test_game.exe %TEST_GAME_SRC% src\server\game.cpp src\rules\combo.cpp src\rules\deck.cpp src\bot\simple_bot.cpp
if errorlevel 1 exit /b 1
build\test_game.exe
if errorlevel 1 exit /b 1
echo [build] test_lan_scan.exe
"%CXX%" %BASE% %INC% -mconsole -o build\test_lan_scan.exe %TEST_LAN_SRC% src\server\room.cpp src\server\game.cpp src\bot\simple_bot.cpp %SHARED_SRC% %NET%
if errorlevel 1 exit /b 1
build\test_lan_scan.exe
if errorlevel 1 exit /b 1
echo [build] test_async_connect.exe
"%CXX%" %BASE% %INC% -mconsole -o build\test_async_connect.exe %TEST_ASYNC_SRC% src\server\room.cpp src\server\game.cpp src\bot\simple_bot.cpp %SHARED_SRC% %NET%
if errorlevel 1 exit /b 1
build\test_async_connect.exe
if errorlevel 1 exit /b 1
echo [build] test_rematch.exe
"%CXX%" %BASE% %INC% -mconsole -o build\test_rematch.exe %TEST_REMATCH_SRC% src\server\room.cpp src\server\game.cpp src\bot\simple_bot.cpp %SHARED_SRC% %NET%
if errorlevel 1 exit /b 1
build\test_rematch.exe
if errorlevel 1 exit /b 1
echo [build] test_display_monitor.exe
"%CXX%" %BASE% %INC% -Isrc\gui -mconsole -o build\test_display_monitor.exe %TEST_DISPLAY_SRC% src\gui\display_monitor.cpp src\gui\settings_store.cpp -luser32
if errorlevel 1 exit /b 1
build\test_display_monitor.exe
exit /b %errorlevel%

:do_server
if not exist build mkdir build
echo [build] ddz_server.exe  (console, no EasyX)
"%CXX%" %BASE% %INC% -mconsole -o build\ddz_server.exe %SRV_SRC% %NET%
exit /b %errorlevel%

:do_console
if not exist "%CON_SRC%" (
    echo [build] skip ddz_console.exe  ^(not created yet^)
    exit /b 0
)
if not exist build mkdir build
echo [build] ddz_console.exe  (C source, C++ link)
"%CC%" -std=c99 %INC% -Wall -Wextra -c %CON_SRC% -o build\console_main.o
if errorlevel 1 exit /b 1
"%CXX%" %BASE% %INC% -mconsole -o build\ddz_console.exe build\console_main.o %SHARED_SRC% src\bot\simple_bot.cpp %NET%
exit /b %errorlevel%

:do_gui
if not exist "src\gui\main.cpp" (
    echo [build] skip ddz_client.exe  ^(not created yet^)
    exit /b 0
)
if not exist build mkdir build
echo [build] ddz_client.exe  (EasyX GUI)
set "GUI_RES="
if exist src\gui\resource.rc (
    echo [build] gui_res.o  - WAV sound resources
    pushd src\gui
    "%WINDRES%" -o "..\..\build\gui_res.o" resource.rc
    if errorlevel 1 (
        popd
        exit /b 1
    )
    popd
    set "GUI_RES=build\gui_res.o"
)
"%CXX%" %BASE% -DUNICODE -D_UNICODE %INC% %GUI_INC% -mwindows -o build\ddz_client.exe %GUI_SRC% %GUI_RES% %SHARED_SRC% %GUI_EXTRA% %GUI% %NET%
exit /b %errorlevel%

:clean
if exist build rmdir /s /q build
echo [build] cleaned
popd
exit /b 0

:fail
echo.
echo [build] FAILED
popd
exit /b 1
