# Bean's reply, spoken by Qwen3-TTS VoiceDesign (mlx-audio) from a description of
# the voice: python design.py MODEL_DIR OUT_DIR. Writes one wav per voice and seed.
import os, sys, wave
os.environ["HF_HUB_OFFLINE"] = "1"
import mlx.core as mx, numpy as np
from mlx_audio.tts.utils import load_model

TEXT = "Done. A quiz for up to eight, with live scores on everyone's phone. I've sent your friends the invite."
VOICES = {
    "warm": "A woman in her late twenties with a warm, friendly, natural voice, smiling while she speaks, relaxed and conversational, clear American English, medium pace.",
    "soft": "A young adult with a gentle, warm and cheerful voice, soft and close to the microphone, natural and unhurried, like a helpful friend, clear English.",
    "bright": "A friendly young woman, upbeat but calm, warm mid-range voice, natural conversational American English, slight smile, medium pace.",
}

model = load_model(sys.argv[1])
out = sys.argv[2]
os.makedirs(out, exist_ok=True)
for name, desc in VOICES.items():
    for seed in (1, 2, 3):
        mx.random.seed(seed)
        parts = list(model.generate(text=TEXT, instruct=desc, lang_code="english"))
        a = np.concatenate([np.asarray(p.audio).reshape(-1) for p in parts])
        sr = parts[0].sample_rate
        with wave.open(f"{out}/{name}-{seed}.wav", "wb") as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(sr)
            w.writeframes((np.clip(a, -1, 1) * 32767).astype("<i2").tobytes())
        print(name, seed, round(len(a) / sr, 2), flush=True)
