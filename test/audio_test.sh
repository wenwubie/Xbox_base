#!/bin/bash
# =============================================================
# audio_test.sh — Orange Pi Zero 3W 音频模块测试
#   播放: MAX98357 (I2S DAC)    录音: ICS43434 (I2S 24bit)
#   声卡: sndi2s0 = hw:0,0
# 用法:
#   sudo ./audio_test.sh play   # 只测播放: 播放 2kHz 测试音,听喇叭
#   sudo ./audio_test.sh rec    # 只测录音: 录音 6s 并分析能量
#   sudo ./audio_test.sh all    # 默认: 播放+录音+频谱闭环测试
# =============================================================
set -u
CARD="hw:0,0"
RATE=48000
FREQ=2000
DUR=6
TONE=/tmp/audio_test_tone.wav
REC=/tmp/audio_test_rec.wav

if [ "$(id -u)" -ne 0 ]; then
  echo "请以 root 运行: sudo ./audio_test.sh [play|rec|all]"
  exit 1
fi

gen_tone() {
python3 - "$TONE" "$FREQ" "$DUR" <<'PY'
import sys, math, struct, wave
path=sys.argv[1]; f=int(sys.argv[2]); dur=int(sys.argv[3]); sr=48000
w=wave.open(path,"wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(sr)
fr=bytearray()
for i in range(sr*dur):
    v=int(14000*math.sin(2*math.pi*f*i/sr))
    fr+=struct.pack("<hh",v,v)
w.writeframes(fr); w.close()
PY
echo "[生成] $TONE : ${FREQ}Hz ${DUR}s"
}

case "${1:-all}" in
  play)
    gen_tone
    echo "[播放] MAX98357 播放 ${FREQ}Hz,请听喇叭是否发声(或用电脑麦克风录)"
    aplay -D "$CARD" "$TONE"
    echo "[完成] 播放结束"
    ;;
  rec)
    echo "[录音] ICS43434 录音 ${DUR}s (S32_LE),请说话/放音乐"
    arecord -D "$CARD" -f S32_LE -r "$RATE" -c 2 -d "$DUR" "$REC"
    python3 - "$REC" <<'PY'
import sys, wave, struct, math
w=wave.open(sys.argv[1],"rb"); n=w.getnframes(); d=w.readframes(n); w.close()
s=struct.unpack("<%di"%(n*2), d)
def s24(v):
    v=(v>>8)&0xffffff
    return v-0x1000000 if v&0x800000 else v
for name,ch in [("L",[s24(v) for v in s[0::2]]),("R",[s24(v) for v in s[1::2]])]:
    rms=math.sqrt(sum(a*a for a in ch)/len(ch))
    print("  %s: rms=%.0f peak=%d"%(name,rms,max(abs(a) for a in ch)))
print("  => rms 明显>0 且随声音变化,说明麦克风正常")
PY
    ;;
  all)
    gen_tone
    echo "[闭环] 播放 ${FREQ}Hz 同时录音,检查是否捕捉到该频率..."
    aplay -D "$CARD" "$TONE" & APID=$!
    sleep 1
    arecord -D "$CARD" -f S32_LE -r "$RATE" -c 2 -d "$DUR" "$REC"
    kill $APID 2>/dev/null; wait $APID 2>/dev/null
    python3 - "$REC" "$FREQ" <<'PY'
import sys, wave, struct, math, cmath
f=int(sys.argv[2])
w=wave.open(sys.argv[1],"rb"); n=w.getnframes(); d=w.readframes(n); w.close()
s=struct.unpack("<%di"%(n*2), d)
def s24(v):
    v=(v>>8)&0xffffff
    return v-0x1000000 if v&0x800000 else v
N=4096
def mag(ch, freq):
    return abs(sum(ch[i]*cmath.exp(-2j*math.pi*freq*i/48000) for i in range(N)))/N
best=(0.0,0,0,0)
for t in range(0, n-N, 4800):
    ch=[s24(v) for v in s[t*2:t*2+N*2:2]]
    m=mag(ch,f)
    if m>best[1]:
        best=(round(t/48000,1), round(m), round(mag(ch,f/2)), round(mag(ch,f*1.5)))
print("  最强 %dHz 窗口: t=%.1fs | %dHz=%d | %.0fHz=%d | %.0fHz=%d"%(f,best[0],f,best[1],f/2,best[2],f*1.5,best[3]))
print("  => 目标频率能量远高于其他频率,说明播放+录音链路都正常")
PY
    ;;
  *)
    echo "用法: sudo $0 [play|rec|all]"
    ;;
esac
