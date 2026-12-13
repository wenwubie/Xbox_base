#!/bin/bash
# 生成启用 i2s0 纯 I2S 声卡(MAX98357 + ICS43434)的 DTB
# 基于当前运行的 base dtb，反编译 -> 修改 i2s0_plat/i2s0_mach -> 重新编译
set -e
KVER=$(uname -r)
DTBDIR=/boot/dtb-$KVER/allwinner
# 始终以原始备份 DTB 为基线，避免重复修改累积
DTB=$DTBDIR/sun60i-a733-orangepi-zero3w.dtb.bak-before-audio
[ -f "$DTB" ] || DTB=$DTBDIR/sun60i-a733-orangepi-zero3w.dtb
SRC=/tmp/audio_base.dts
OUT=/tmp/audio_new.dts

dtc -I dtb -O dts "$DTB" -o "$SRC" 2>/dev/null
cp "$SRC" "$OUT"

python3 - <<'PY'
import re
p="/tmp/audio_new.dts"
s=open(p,encoding="utf-8").read()

# 1) 启用 i2s0_plat: 在 i2s0_plat@2532000 节点内把 status="disabled" 改成 "okay"
def enable_in_node(text, node_start, replacement_status):
    i=text.index(node_start)
    j=text.index("\n\t\t};", i)  # 节点结束(顶层 soc 子节点缩进 \t\t)
    seg=text[i:j]
    seg=seg.replace('status = "disabled";', 'status = "okay";', 1)
    return text[:i]+seg+text[j:]

s=enable_in_node(s, "i2s0_plat@2532000 {", "okay")

# 2) 改写 i2s0_mach 为纯 I2S (sndi2s)：
#    - name allwinner-ac101 -> sndi2s0
#    - slot-num 4 -> 2 (立体声 2 slot)
#    - 去掉 frame-master/bitclock-master 对 cpu 的引用保持即可
#    - codec 子节点删除 sound-dai(指向不存在的 AC101 phandle 0x13e)，用 dummy codec
i=s.index("i2s0_mach {")
j=s.index("\n\t\t};", i)
seg=s[i:j]
seg=seg.replace('soundcard-mach,name = "allwinner-ac101";', 'soundcard-mach,name = "sndi2s0";')
seg=seg.replace('soundcard-mach,slot-num = <0x04>;', 'soundcard-mach,slot-num = <0x02>;')
# ICS43434 输出 24-bit I2S，需 32-bit slot 左对齐；16-bit slot 会导致数据错位
seg=seg.replace('soundcard-mach,slot-width = <0x10>;', 'soundcard-mach,slot-width = <0x20>;')
# 删除 AC101 专属的 routing/jack/pin-switches 属性：dummy codec 没有这些 DAPM pin，
# 保留会导致 snd_soc_bind_card 添加 route 失败并回退整个声卡
seg=re.sub(r'\n\s*soundcard-mach,jack-support = [^\n]*', '', seg)
seg=re.sub(r'\n\s*soundcard-mach,pin-switches = [^\n]*', '', seg)
seg=re.sub(r'\n\s*soundcard-mach,routing = [^\n]*', '', seg)
# 删除 codec 子节点中的 sound-dai 行(保留 codec 节点，使其走 dummy)
seg=re.sub(r'\n(\s*)sound-dai = <0x13e>;', '', seg)
s=s[:i]+seg+s[j:]

open(p,"w",encoding="utf-8").write(s)
print("modified dts written")
PY

# 校验语法并编译（warnings 不影响生成，忽略）
dtc -I dts -O dtb "$OUT" -o /tmp/audio_new.dtb 2>/tmp/dtc_audio_warn.log
echo "COMPILE_RC=$?"
ls -la /tmp/audio_new.dtb
# 验证关键属性
echo "=== verify ==="
dtc -I dtb -O dts /tmp/audio_new.dtb 2>/dev/null | grep -A8 "i2s0_plat@2532000" | grep status | head -1
dtc -I dtb -O dts /tmp/audio_new.dtb 2>/dev/null | grep -A6 "i2s0_mach {" | grep -E "name|slot-num"
