@echo off
REM 拉取第三方依赖（需联网）。vendor 内容不入库，见 .gitignore
if not exist vendor mkdir vendor

if not exist vendor\imgui\imgui.h (
  git clone --depth 1 https://github.com/ocornut/imgui.git vendor\imgui
)

if not exist vendor\nlohmann\json.hpp (
  mkdir vendor\nlohmann 2>nul
  powershell -NoProfile -Command "$ProgressPreference='SilentlyContinue'; Invoke-WebRequest -Uri 'https://raw.githubusercontent.com/nlohmann/json/v3.11.3/single_include/nlohmann/json.hpp' -OutFile 'vendor\nlohmann\json.hpp'"
)

if not exist vendor\shv_sdk\inc\main.h (
  git clone --depth 1 https://github.com/zmonoid/deepdrive-scripthookv.git vendor\shv_sdk
)

echo deps ok
