# src/fallback

过渡目录。这里只剩下尚未迁入 `src/platform/<os>/` 的平台兜底代码，它们由
`src/bindings/c/CMakeLists.txt` 按绝对路径加入公开库：

| 文件 | 去向 |
|---|---|
| `LinuxDirectGatt.h/.cpp` | L 阶段迁入 `src/platform/linux/` |
| `LinuxBluezState.h` | L 阶段重写为自有 BlueZ cache 的只读视图 |
| `AppleBluetoothDiagnostics.h/.mm` | A 阶段合并进 Apple 后端的 central |

这个目录不再定义任何 CMake 目标：公开库由 `src/bindings/` 定义。全部平台切到
native 后，本目录随 `src/vendor/orbble` 一起删除。
