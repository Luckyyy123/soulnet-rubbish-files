@echo off
setlocal
if not defined BS_FUZZ_VCVARS64 set "BS_FUZZ_VCVARS64=D:\VS\VC\Auxiliary\Build\vcvars64.bat"
if not defined BS_FUZZ_CMAKE set "BS_FUZZ_CMAKE=D:\VS\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
call "%BS_FUZZ_VCVARS64%" >nul
if errorlevel 1 exit /b 2
set "BS_FUZZ_BUILD=%~dp0..\..\work\local_fuzz_candidate\build"
"%BS_FUZZ_CMAKE%" -S "%~dp0." -B "%BS_FUZZ_BUILD%" -A x64
if errorlevel 1 exit /b 3
"%BS_FUZZ_CMAKE%" --build "%BS_FUZZ_BUILD%" --config Release --parallel 4
exit /b %errorlevel%
