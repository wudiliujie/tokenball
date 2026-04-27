# 第三方依赖

## nlohmann/json

为避免引入子模块或联网拉取，TokenBall 使用 **单头文件版** `nlohmann/json`。

### 手动下载步骤（构建前必须完成一次）

下载最新单头文件，放到 `client/third_party/nlohmann/json.hpp`：

```bash
# Linux / macOS
curl -L -o client/third_party/nlohmann/json.hpp \
  https://github.com/nlohmann/json/releases/latest/download/json.hpp
```

```powershell
# Windows PowerShell
Invoke-WebRequest `
  -Uri https://github.com/nlohmann/json/releases/latest/download/json.hpp `
  -OutFile client\third_party\nlohmann\json.hpp
```

CMake 在 configure 阶段会检查该文件存在性，缺失则 `FATAL_ERROR` 并提示路径。

## 其他

本项目刻意不引入其他第三方库，只用：
- Windows 系统库（`winhttp.lib`、`d2d1.lib`、`dwrite.lib`、`dcomp.lib` 等）
- C++17 标准库
- nlohmann/json（单头）
