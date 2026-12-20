# The Christmas reply in the panel's own voice: Qwen3-TTS Base (mlx-audio) clones
# reply.wav from its transcript, so the timbre and the pace carry over. VoiceDesign
# with the same description and seed does not: a longer text samples a different
# speaker (lower, flatter). python clone.py MODEL_DIR OUT_DIR [SEED...]. One wav per
# seed (1 to 3 unless given).
import os, sys, wave
os.environ["HF_HUB_OFFLINE"] = "1"
import mlx.core as mx, numpy as np
from mlx_audio.tts.utils import load_model

REF_TEXT = "Done. A quiz for up to eight, with live scores on everyone's phone. I've sent your friends the invite."
TEXT = "Done. A Christmas quiz for up to eight, with live scores on everyone's phone. I've sent your friends the invite."

with wave.open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "reply.wav")) as w:
    ref_sr = w.getframerate()
    ref = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").astype(np.float32) / 32768
model = load_model(sys.argv[1])
assert ref_sr == model.sample_rate, (ref_sr, model.sample_rate)
out = sys.argv[2]
os.makedirs(out, exist_ok=True)
for seed in [int(s) for s in sys.argv[3:]] or (1, 2, 3):
    mx.random.seed(seed)
    parts = list(model.generate(text=TEXT, ref_audio=mx.array(ref), ref_text=REF_TEXT, lang_code="english"))
    a = np.concatenate([np.asarray(p.audio).reshape(-1) for p in parts])
    sr = parts[0].sample_rate
    with wave.open(f"{out}/clone-{seed}.wav", "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(sr)
        w.writeframes((np.clip(a, -1, 1) * 32767).astype("<i2").tobytes())
    print(seed, round(len(a) / sr, 2), flush=True)
