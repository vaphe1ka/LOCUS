@echo off
setlocal
set "LOCUS_ONLINE_ISSUER=https://127.0.0.1:5444/realms/locus"
set "LOCUS_ONLINE_API=https://127.0.0.1:5445"
echo LOCUS private online test: start the Linux stand first.
echo Setup: https://github.com/vaphe1ka/LOCUS-Online/blob/main/infra/dev/README.md
call "%~dp0build_and_run.bat" %*
exit /b %errorlevel%
