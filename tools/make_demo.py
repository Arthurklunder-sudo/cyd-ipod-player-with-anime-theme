"""Create an original, short chiptune demo for the SD card."""
import math
import struct
import wave
from pathlib import Path

rate = 22050
melody = [72, 76, 79, 83, 79, 76, 74, 77, 81, 84, 81, 77, 76, 79, 83, 86,
          84, 81, 79, 76, 74, 77, 81, 79, 76, 74, 72, 76, 79, 76, 74, 72]
bass = [48, 48, 53, 53, 52, 52, 55, 55]
out = bytearray()
length = int(rate * 0.25)
for step, note in enumerate(melody):
    freq = 440 * 2 ** ((note - 69) / 12)
    low = 440 * 2 ** ((bass[step // 4] - 69) / 12)
    for i in range(length):
        t = i / rate
        env = min(1, i / 180, (length - 1 - i) / 700)
        sound = (math.sin(2 * math.pi * freq * t)
                 + 0.22 * math.sin(4 * math.pi * freq * t)
                 + 0.32 * math.sin(2 * math.pi * low * t))
        out.extend(struct.pack("<h", int(8500 * env * sound)))
path = Path("web/demo.wav")
with wave.open(str(path), "wb") as file:
    file.setnchannels(1)
    file.setsampwidth(2)
    file.setframerate(rate)
    file.writeframes(out)
