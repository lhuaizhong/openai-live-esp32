#!/usr/bin/env python3
"""Collect credentials locally for the Xingzhi Cube firmware."""

import getpass
import json
import os
import sys
from pathlib import Path

from prepare_voice import load_wifi, validate_base_url


def main():
    if not sys.stdin.isatty() or not sys.stderr.isatty():
        raise SystemExit("请在本机终端运行此脚本。")
    os.umask(0o077)
    private = Path.home() / ".config/openai-live-esp32"
    private.mkdir(parents=True, exist_ok=True, mode=0o700)
    wifi = private / "wifi.json"
    key_file = private / "api-key"
    if wifi.exists() or key_file.exists():
        if input("已有配置，覆盖这两个文件？输入 yes 确认：") != "yes":
            return
    base_url = input("API base_url（留空使用 https://api.openai.com/v1）：").strip()
    if base_url:
        try:
            base_url = validate_base_url(base_url)
        except ValueError as error:
            raise SystemExit(str(error)) from None
    ssid = input("2.4 GHz Wi-Fi 名称：")
    password = getpass.getpass("Wi-Fi 密码（开放网络直接回车）：")
    key = getpass.getpass("OpenAI API Key：").strip()
    if not key or any(char.isspace() for char in key):
        raise SystemExit("请填写完整的 API Key。")
    pending = private / "wifi.json.tmp"
    with pending.open("x", encoding="utf-8") as stream:
        profile = {"ssid": ssid, "password": password}
        if base_url:
            profile["base_url"] = base_url
        json.dump(profile, stream, ensure_ascii=False)
    try:
        load_wifi(pending)
        key_file.touch(mode=0o600)
        key_file.chmod(0o600)
        key_file.write_text(key + "\n", encoding="utf-8")
        pending.replace(wifi)
    except ValueError as error:
        raise SystemExit(str(error)) from None
    finally:
        pending.unlink(missing_ok=True)
    print("已保存 Wi-Fi 和 API Key，可以重新编译并烧录。")


if __name__ == "__main__":
    main()
