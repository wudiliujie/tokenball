# TokenBall Windows 客户端

C++17 + 纯 Win32 + WinHTTP，单 exe 无外部 DLL 依赖（链接静态 CRT）。

## 产物

- `tokenball_cli.exe`：控制台 demo，可拉取服务端 `/api/usage/today` 并打印汇总。
- `TokenBall.exe`（GUI 悬浮球）：阶段 E 起加入。默认 GDI+ + `UpdateLayeredWindow`
  管线；带 `-DTOKENBALL_USE_DCOMP=ON` 时额外编译 D2D/DComp 骨架
  （`BallWindowDComp.{h,cpp}`，暂未接入主入口，留待后续阶段替换）。

## 依赖

- Windows 10 1903+（最终 GUI 阶段需要 DComp，CLI 阶段 Win10/11 通用）
- MSVC 2022 (v143) 或更高，附带 Windows SDK 10.0.22000+
- CMake 3.20+
- 单头文件 `nlohmann/json.hpp`，**手动**放到 `client/third_party/nlohmann/json.hpp`
  （详见 `third_party/README.md`，CMake configure 阶段会校验）

## 构建

### MSVC 2022（Visual Studio 生成器）

```cmd
cd client
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

产物路径：`client\build\Release\tokenball_cli.exe`

### Ninja（推荐，编译更快）

需要先在 *Developer Command Prompt for VS 2022* 中：

```cmd
cd client
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

产物路径：`client\build\tokenball_cli.exe`

### 一键脚本

```cmd
cd client
build_windows.bat            REM VS 2022 生成器 + Release
build_windows.bat ninja      REM 改用 Ninja（需在 VS Dev Cmd 里）
build_windows.bat ninja dcomp  REM 额外编译 D2D/DComp 可选管线
```

产物：`client\build\Release\TokenBall.exe`、`client\build\Release\tokenball_cli.exe`。

## 运行 CLI demo

```cmd
tokenball_cli.exe http://192.0.2.10:8787/api/usage/today
```

输出形如：

```
status=200
date=2026-04-23
total_tokens=46452808
total_cost_usd=46.9010
updated_at=2026-04-23T22:45:35+08:00
model                         |       input |      output |     cache_r |     cache_c |     cost_usd
claude-haiku-4-5-20251001     |         182 |        9773 |     2547346 |       91849 |       0.4186
claude-opus-4-7               |         844 |      457769 |    41021312 |     2323733 |      46.4824
```

失败时 stderr 输出异常信息，退出码 1。

## 配置示例（阶段 H 才落地，先做参考）

`%APPDATA%\TokenBall\config.json`：

```json
{
  "server_url": "http://192.0.2.10:8787",
  "refresh_interval_sec": 60,
  "window_pos": { "x": 100, "y": 100 },
  "opacity": 0.85
}
```

## 开发者备注

- DTO 解析（`src/Dto.cpp`）是平台无关的，可在 Linux 上用 `g++ -std=c++17` 直接编译
  `test/dto_test.cpp` 验证。CMake 在 Linux 上自动启用 `dto_test` 目标。
- HTTP 层（`src/HttpClient.cpp`）只在 Windows 构建（依赖 WinHTTP），不做跨平台抽象。
