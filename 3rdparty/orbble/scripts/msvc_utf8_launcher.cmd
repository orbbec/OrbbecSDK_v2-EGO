@echo off
rem Match Ninja's UTF-8 /showIncludes prefix even with localized MSVC resources.
chcp 65001 >nul
if errorlevel 1 exit /b 1
%*
exit /b %errorlevel%
