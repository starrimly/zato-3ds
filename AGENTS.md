# AGENTS.md — zato-3ds 项目开发与构建约定

## 1. Docker 完整路径（必读，防 `VERIFY_STUCK`）

本机已安装 Docker Desktop（镜像 `devkitpro/devkitarm:latest`），但 **`docker` 不在系统 `PATH` 中**。直接调用 `docker ...` 会触发 `'docker' 不是内部或外部命令` / `The term 'docker' is not recognized`，并在工头 `--verify-cmd` 中导致 `VERIFY_STUCK`。

- **唯一可靠可执行路径**：`C:\Program Files\Docker\Docker\resources\bin\docker.exe`
- **PowerShell 终端写法**（必须带 `&` 与引号，多条命令用 `;`）：
  ```powershell
  & "C:\Program Files\Docker\Docker\resources\bin\docker.exe" info --format '{{.ServerVersion}}'
  ```
- **cmd / 工头 `--verify-cmd` 写法（重要）**：`dsh-worker.mjs --verify-cmd` 在 Windows 下固定走 `cmd.exe`，**禁止加 PowerShell 的 `&` 前缀，也不要用 `;` 分隔命令**（否则 `cmd.exe` 会报 `此时不应有 &。` 或把 `;` 拼进文件名），统一用双引号直调 + `&&` 串联：
  ```cmd
  "C:\Program Files\Docker\Docker\resources\bin\docker.exe" run --rm -v "D:\Workspace\zato-3ds:/work" devkitpro/devkitarm:latest bash -lc "make -C /work/source_engine ROMFS=/work/dist/romfs -j4"
  ```

### 常用交叉编译与验收命令（PowerShell）

- **仅编译 3DS C++ 引擎（`.elf` / `.3dsx`）**：
  ```powershell
  & "C:\Program Files\Docker\Docker\resources\bin\docker.exe" run --rm -v "D:\Workspace\zato-3ds:/work" devkitpro/devkitarm:latest bash -lc "make -C /work/source_engine ROMFS=/work/dist/romfs -j4"
  ```
- **同步复制构建产物到 `dist/`**：
  ```powershell
  & "C:\Program Files\Docker\Docker\resources\bin\docker.exe" run --rm -v "D:\Workspace\zato-3ds:/work" devkitpro/devkitarm:latest bash -lc "make -C /work/source_engine ROMFS=/work/dist/romfs -j4 && cp -f /work/source_engine/zato-3ds.elf /work/dist/zato-3ds.elf && cp -f /work/source_engine/zato-3ds.3dsx /work/dist/zato-3ds.3dsx"
  ```
- **全量容器构建（含 `.t3x` / `.elf` / `.3dsx` / `.bnr` / `.smdh`，注意先清 CRLF）**：
  ```powershell
  & "C:\Program Files\Docker\Docker\resources\bin\docker.exe" run --rm -v "D:\Workspace\zato-3ds:/work" devkitpro/devkitarm:latest bash -lc "sed -i 's/\r$//' /work/scripts/docker_build_3ds.sh && bash /work/scripts/docker_build_3ds.sh"
  ```
- **反查 3DS 崩溃地址**：
  ```powershell
  & "C:\Program Files\Docker\Docker\resources\bin\docker.exe" run --rm -v "D:\Workspace\zato-3ds:/work" devkitpro/devkitarm:latest bash -lc "/opt/devkitpro/devkitARM/bin/arm-none-eabi-addr2line -e /work/dist/zato-3ds.elf -f -C -i <PC> <LR>"
  ```

## 2. CIA 打包与 RSF 红线

- 容器内基础镜像为 Debian Bookworm（GLIBC 2.36），无法运行 Linux 版 `makerom v0.19.0`。**CIA 打包必须在 Windows 宿主机执行**：
  ```powershell
  python scripts/pack_cia_win.py
  ```
- `scripts/pack_cia_win.py` 内置 `verify_cia_exheader()` 自动断言；修改 `assets_native/zato.rsf` 时保持 `Priority : 16`（`makerom` 对 `Application` 会自动 `+32`，最终 ExHeader 为 `48`，误写 `48` 会导致内核调度器 `KScheduler` 崩溃）。

## 3. 工头模式与本机执行约束

- **PowerShell 语法**：多条命令用 `;` 分隔，不要用 `&&`（容器内 `bash -lc "..."` 内部除外）。
- **Antigravity 终端**：本机 Scoop `pwsh` 需设 `BypassSandbox: true`。
- **DSH Worker 沙箱 ACL 阻断**：若 DSH worker 在 `workspace-write` 内执行终端命令触发 `SetNamedSecurityInfoW`（Win32 错误 5），属已知沙箱授权问题，无需在 worker 内反复重试命令，直接完成代码修改并交由工头侧 `--verify-cmd`（务必使用上述 Docker 完整路径）执行验收。
- **实机推机与日志拉取（New 3DS ftpd 默认 `10.239.242.40:5000`）**：
  ```powershell
  python scripts/ftp_deploy.py --host 10.239.242.40 --port 5000 --put dist/zato-3ds.cia /cias/zato-3ds.cia
  python scripts/ftp_deploy.py --host 10.239.242.40 --port 5000 --get-log /3ds/zato-3ds/audit_log.txt dist/audit_log.txt
  ```
