@echo off
chcp 65001 >nul
cd /d "%~dp0"
echo 正在启动 HKR Studio (HIKARI STUDIO) 本地预览服务器...
echo 启动后请在浏览器打开：http://127.0.0.1:7862
where py >nul 2>nul
if %errorlevel%==0 (
    py -3 -m http.server 7862 --bind 127.0.0.1
    goto :end
)
where python >nul 2>nul
if %errorlevel%==0 (
    python -m http.server 7862 --bind 127.0.0.1
    goto :end
)
echo 未检测到 Python 3 环境，请先安装 Python 3 或使用任意静态服务器（如 npx serve / Live Server）启动当前目录。
:end
pause
