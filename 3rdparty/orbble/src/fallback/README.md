# src/fallback

过渡目录。这里只剩下尚未迁入 `src/platform/<os>/` 的平台兜底代码，它们由
`src/bindings/CMakeLists.txt` 按绝对路径加入公开库：

| 文件 | 去向 |
|---|---|
| `AppleBluetoothDiagnostics.h/.mm` | A 阶段合并进 Apple 后端的 central |

这个目录不再定义任何 CMake 目标：公开库由 `src/bindings/` 定义。Apple 兜底
合并进 `src/platform/apple/` 后即可删除本目录。