@echo off
rem Compila o Voidbar.exe, fecha o VoidBar se estiver aberto e abre a versao nova.
rem Compila primeiro com outro nome: se der erro, a barra aberta continua funcionando.
setlocal
cd /d "%~dp0"

where g++ >nul 2>nul || (echo g++ nao encontrado no PATH. Instale o MinGW-w64 ^(veja o README^). & goto :erro)
where windres >nul 2>nul || (echo windres nao encontrado no PATH. Instale o MinGW-w64 ^(veja o README^). & goto :erro)

echo Compilando...
windres voidbar.rc -o voidbar_res.o || goto :erro
rem Alguns MinGW juntam um manifesto proprio ao .exe, que conflita com o voidbar.manifest.
rem O -B. faz o g++ usar este, vazio, no lugar.
g++ -c -x c++ nul -o default-manifest.o || goto :erro
g++ -B. -std=c++17 -Os -s -municode -mwindows -DUNICODE -D_UNICODE voidbar.cpp voidbar_res.o -o Voidbar_novo.exe -static ^
    -ldwmapi -lcomdlg32 -lcomctl32 -lshell32 -lole32 -luuid -lpsapi -lgdi32 -ladvapi32 -lgdiplus || goto :erro

rem Pede para fechar, espera ate uns 5 s e so entao encerra a forca.
taskkill /im Voidbar.exe >nul 2>nul
set /a n=0
:espera
tasklist /fi "imagename eq Voidbar.exe" 2>nul | find /i "Voidbar.exe" >nul || goto :troca
set /a n+=1
if %n% geq 6 taskkill /f /im Voidbar.exe >nul 2>nul
if %n% geq 9 (echo Nao foi possivel fechar o VoidBar. & goto :erro)
ping -n 2 127.0.0.1 >nul
goto :espera

:troca
move /y Voidbar_novo.exe Voidbar.exe >nul || goto :erro
start "" "%~dp0Voidbar.exe"
echo Pronto.
exit /b 0

:erro
if exist Voidbar_novo.exe del Voidbar_novo.exe
echo.
echo Falhou: o Voidbar.exe nao foi atualizado.
pause
exit /b 1
