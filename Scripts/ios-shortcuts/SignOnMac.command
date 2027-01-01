#!/bin/zsh
set -eu

base="${0:A:h}"
out="$base/signed"
mkdir -p "$out"

if [[ ! -x /usr/bin/shortcuts || ! -x /usr/bin/plutil ]]; then
    echo "缺少 macOS 系统快捷指令工具（/usr/bin/shortcuts）。"
    exit 1
fi

tmp_dir="$(/usr/bin/mktemp -d -t PasteOrbit.XXXXXX)"
trap '/bin/rm -rf "$tmp_dir"' EXIT

for plist in "$base/PasteOrbitPair.plist" "$base/发到贴环.plist" "$base/从贴环拉取.plist"; do
    name="${plist:t:r}"
    tmp="$tmp_dir/$name.shortcut"
    /usr/bin/plutil -lint "$plist"
    /usr/bin/plutil -convert binary1 -o "$tmp" "$plist"
    echo "正在签名：$name.shortcut ..."
    /usr/bin/shortcuts sign --mode anyone --input "$tmp" --output "$out/$name.shortcut"
done

echo ""
echo "全部签名完成：$out"
echo "将这 3 个 .shortcut 文件 AirDrop 到 iPhone 点「添加快捷指令」即可直接使用。"
/usr/bin/open "$out"
