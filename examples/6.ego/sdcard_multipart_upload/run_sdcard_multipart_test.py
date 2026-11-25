#!/usr/bin/env python3
"""Run one end-to-end EGO SD-card multipart upload test.

The script deliberately starts a new sample process for every query. This
verifies that the application can exit after submitting the full plan and
resume from the session file later.
"""

from __future__ import annotations

import argparse
import getpass
import json
import os
import re
import shutil
import subprocess
import sys
import time
import uuid
from pathlib import Path


PROGRESS_RE = re.compile(
    r"^(?P<phase>[^|]+)\s*\|\s*(?P<done>\d+)\s*/\s*(?P<total>\d+)\s*parts\s*\|\s*"
    r"(?P<bytes>\d+)\s*/\s*(?P<size>\d+)\s*bytes"
)


def find_executable(explicit: str | None) -> Path:
    if explicit:
        path = Path(explicit).expanduser().resolve()
        if not path.is_file():
            raise SystemExit(f"找不到示例可执行文件: {path}")
        return path

    name = "ob_ego_sdcard_multipart_upload.exe" if os.name == "nt" else "ob_ego_sdcard_multipart_upload"
    sample_dir = Path(__file__).resolve().parent
    root = next(
        (parent for parent in sample_dir.parents if (parent / "examples").is_dir() and (parent / "CMakeLists.txt").is_file()),
        sample_dir,
    )
    candidates = [
        root / "build_64" / "win_x64" / "bin" / name,
        root / "build" / "bin" / name,
        root / "build" / name,
        root / "build_64" / name,
    ]
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    raise SystemExit(
        f"找不到 {name}。请先构建示例，或使用 --exe 指定完整路径。"
    )


def choose_python() -> str:
    configured = os.environ.get("ORBBEC_COS_PYTHON")
    if configured:
        return configured
    return shutil.which("python") or shutil.which("python3") or sys.executable


def load_config(path: Path) -> dict[str, object]:
    if not path.is_file():
        return {}
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise SystemExit(f"无法读取配置文件 {path}: {error}") from error
    if not isinstance(value, dict):
        raise SystemExit(f"配置文件必须是 JSON 对象: {path}")
    return value


def configure_cos(args: argparse.Namespace) -> str:
    python = choose_python()
    check = subprocess.run(
        [python, "-c", "import qcloud_cos"],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    if check.returncode:
        raise SystemExit(
            f"{python} 未安装 cos-python-sdk-v5，请执行 {python} -m pip install cos-python-sdk-v5"
        )

    values = {
        "TENCENT_COS_REGION": args.region or os.environ.get("TENCENT_COS_REGION"),
        "TENCENT_COS_BUCKET": args.bucket or os.environ.get("TENCENT_COS_BUCKET"),
        "TENCENT_COS_SECRET_ID": args.secret_id or os.environ.get("TENCENT_COS_SECRET_ID"),
        "TENCENT_COS_SECRET_KEY": args.secret_key or os.environ.get("TENCENT_COS_SECRET_KEY"),
    }
    if not values["TENCENT_COS_REGION"]:
        values["TENCENT_COS_REGION"] = input("COS Region: ").strip()
    if not values["TENCENT_COS_BUCKET"]:
        values["TENCENT_COS_BUCKET"] = input("COS Bucket: ").strip()
    if not values["TENCENT_COS_SECRET_ID"]:
        values["TENCENT_COS_SECRET_ID"] = input("COS SecretId: ").strip()
    if not values["TENCENT_COS_SECRET_KEY"]:
        values["TENCENT_COS_SECRET_KEY"] = getpass.getpass("COS SecretKey: ")
    if any(not value for value in values.values()):
        raise SystemExit("COS 配置不完整")

    os.environ.update(values)
    if args.session_token:
        os.environ["TENCENT_COS_SESSION_TOKEN"] = args.session_token
    if args.ca_file:
        os.environ["TENCENT_COS_CA_FILE"] = args.ca_file
    os.environ["ORBBEC_COS_PYTHON"] = python
    return python


def run_sample(executable: Path, arguments: list[str]) -> tuple[int, list[str]]:
    command = [str(executable), *arguments]
    print("$ " + " ".join(f'"{item}"' if " " in item else item for item in command))
    process = subprocess.Popen(
        command,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    lines: list[str] = []
    assert process.stdout is not None
    for line in process.stdout:
        line = line.rstrip()
        if line:
            print(line, flush=True)
            lines.append(line)
    return process.wait(), lines


def latest_progress(lines: list[str]) -> tuple[str, int, int, int, int] | None:
    for line in reversed(lines):
        match = PROGRESS_RE.match(line)
        if match:
            return (
                match["phase"].strip(),
                int(match["done"]),
                int(match["total"]),
                int(match["bytes"]),
                int(match["size"]),
            )
    return None


def main() -> int:
    parser = argparse.ArgumentParser(description="EGO SD-card multipart COS test")
    parser.add_argument("--config", help="JSON configuration path, default sdcard_multipart_test.json")
    parser.add_argument("--device", help="usb, usb:SERIAL, or net:IP")
    parser.add_argument("--sd-path", help="SD-card-relative file path")
    parser.add_argument("--region", help="COS region, or TENCENT_COS_REGION")
    parser.add_argument("--bucket", help="COS bucket, or TENCENT_COS_BUCKET")
    parser.add_argument("--secret-id", help="COS SecretId, or TENCENT_COS_SECRET_ID")
    parser.add_argument("--secret-key", help="COS SecretKey, or TENCENT_COS_SECRET_KEY")
    parser.add_argument("--session-token", help="COS temporary session token")
    parser.add_argument("--ca-file", help="COS CA bundle path")
    parser.add_argument("--object-key", help="COS object key, generated when omitted")
    parser.add_argument("--session", help="local session path, generated when omitted")
    parser.add_argument("--exe", help="multipart sample executable path")
    parser.add_argument("--timeout", type=int, help="upload timeout in seconds")
    parser.add_argument("--poll", type=int, help="query interval in seconds")
    args = parser.parse_args()

    default_config = Path(__file__).resolve().parent / "sdcard_multipart_test.json"
    config_path = Path(args.config).expanduser() if args.config else default_config
    config = load_config(config_path)
    for name in ("device", "sd_path", "region", "bucket", "secret_id", "secret_key", "session_token", "ca_file", "object_key", "session", "exe", "timeout", "poll"):
        if getattr(args, name) is None and name in config:
            setattr(args, name, config[name])
    args.device = args.device or "usb"
    if not args.sd_path:
        raise SystemExit(f"请在 {config_path} 中配置 sd_path，或通过 --sd-path 指定")
    args.timeout = args.timeout or 3600
    args.poll = args.poll or 10

    executable = find_executable(args.exe)
    configure_cos(args)
    stamp = time.strftime("%Y%m%d-%H%M%S") + "-" + uuid.uuid4().hex[:8]
    session = Path(args.session).expanduser() if args.session else executable.parent / f"sdcard-{stamp}.session"
    object_key = args.object_key or f"demo/automation/{stamp}/{Path(args.sd_path).name}"
    session.parent.mkdir(parents=True, exist_ok=True)

    print(f"设备: {args.device}")
    print(f"SD 文件: {args.sd_path}")
    print(f"COS 对象: {object_key}")
    print(f"会话文件: {session}")
    submit_code, _ = run_sample(executable, ["submit", args.device, str(session), args.sd_path, object_key])
    if submit_code:
        print("提交失败。请保留会话文件，使用 query 或 watch 检查设备状态。", file=sys.stderr)
        return submit_code

    deadline = time.monotonic() + args.timeout
    while time.monotonic() < deadline:
        query_code, lines = run_sample(executable, ["query", args.device, str(session)])
        progress = latest_progress(lines)
        if progress:
            phase, done, total, sent, size = progress
            if phase == "ready to merge" and done == total and sent == size:
                complete_code, _ = run_sample(executable, ["complete", args.device, str(session)])
                if complete_code == 0:
                    print("自动化测试通过：退出后续查、全部分片上传、COS 合并和对象大小校验均成功。")
                return complete_code
            if phase in {"failed", "cancelled"}:
                print("设备任务进入失败或取消状态，请根据上面的分片错误处理。", file=sys.stderr)
                return 1
        if query_code and not progress:
            return query_code
        time.sleep(args.poll)

    print(f"等待超过 {args.timeout} 秒，任务和会话文件已保留。", file=sys.stderr)
    return 124


if __name__ == "__main__":
    raise SystemExit(main())
