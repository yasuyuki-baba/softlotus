"""Render the documentation clips from the factory bank with constant gain per clip."""

from array import array
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import wave


def levels(path):
    log = subprocess.run(
        ["ffmpeg", "-nostats", "-i", path, "-af", "loudnorm=print_format=json", "-f", "null", "-"],
        check=True, stderr=subprocess.PIPE, text=True).stderr
    data, _ = json.JSONDecoder().raw_decode(log[log.rindex("{"):])
    return float(data["input_i"]), float(data["input_tp"])


def dry_input(path):
    # Longer decay settings append silence to both WAVs. Compare the played part.
    with wave.open(str(path), "rb") as audio:
        return (audio.getframerate(), audio.getnchannels(), audio.getsampwidth(),
                audio.readframes(audio.getnframes()).rstrip(b"\0"))


# See docs/audio/README.md for the exact recordings and tempo choices.
TAKES = [
    ("arpeggio", 68, "arp.wav", "84d425320caaebb350e00b0f71db4aa172ad050474e193122251ecfb24a07803"),
    ("loop", 71, "strat.wav", "76f992edd65dbe004fcf8d380552002e970d5b8c01e2ef16a005ed4f90101722"),
    ("strum", 72, "riff1.wav", "66d8ad132212fae19a7814cbe96b5b4a503f37360e3b5312f4ed080992f3b4a6"),
]


def straight_strum(pcm, bpm):
    # Pick sustained attacks from each pass of Riff 1. Leave out the swung upstrokes.
    # Source times refer to the original recording, before any edits.
    passes = [
        (1.356, 3.289, 3.711),
        (4.961, 6.869, 7.299),
        (8.468, 10.366, 10.796),
        (11.978, 13.958, 14.359),
    ]
    rate = 48000
    eighth = round(30 * rate / bpm)
    samples = array("h", pcm.read_bytes())
    if sys.byteorder == "big":
        samples.byteswap()
    mono = samples[::2]
    result = array("h")

    def stroke(at, slots, gain):
        # Keep a short lead-in and taper the splice before the next pick.
        start = round((at - .020) * rate)
        length = slots * eighth
        for i in range(length):
            fade = min(1., i / 600, (length - 1 - i) / (2400 if slots == 1 else 8400))
            value = round(mono[start + i] * gain * fade)
            result.append(value)
            result.append(value)

    for i, (ring, low, high) in enumerate(passes):
        other = passes[(i + 1) % len(passes)]
        stroke(ring, 2, 1.)
        stroke(other[0], 2, .86)
        stroke(low, 1, 1.)
        stroke(other[1], 1, .78)
        stroke(high, 1, 1.)
        stroke(other[2], 1, .78)
    stroke(passes[0][0], 3, 1.)
    if sys.byteorder == "big":
        result.byteswap()
    pcm.write_bytes(result.tobytes())


def prepare(source, pcm, take, bpm):
    filters = ["aresample=48000", "pan=stereo|c0=c0|c1=c0"]
    if take == "loop":
        end = 16 * 60 / bpm
        filters.extend([f"atrim=end={end}", f"afade=t=out:st={end - .08}:d=0.08"])
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", source, "-af", ",".join(filters),
                    "-f", "s16le", pcm], check=True)
    if take == "strum":
        straight_strum(pcm, bpm)


def render_demo(clips, gains, output):
    # Use the original WAVs so the featured performances are encoded only once.
    pairs = ("strum/soft-lotus", "lotus-choir", "loop/prism-drift")
    inputs, filters, streams = [], [], []
    start = 0
    for pair in pairs:
        wet = Path(pair)
        for name in (wet.with_name("dry"), wet):
            index = len(streams)
            inputs.extend(["-i", clips[name]])
            gap = 500 if name != wet else 1000
            if index == len(pairs) * 2 - 1:
                gap = 0
            filters.append(f"[{index}:a]volume={gains[name]}dB,apad=pad_dur={gap}ms[a{index}]")
            streams.append(f"[a{index}]")
            print(f"{start:.2f} s  {name}")
            with wave.open(str(clips[name]), "rb") as audio:
                start += audio.getnframes() / audio.getframerate() + gap / 1000
    filters.append("".join(streams) + f"concat=n={len(streams)}:v=0:a=1[demo]")
    dest = output / "soft-lotus-guitar-demo.mp3"
    subprocess.run(["ffmpeg", "-v", "error", "-y", *inputs, "-filter_complex", ";".join(filters),
                    "-map", "[demo]", "-metadata", "title=Soft Lotus - Guitar Demo",
                    "-metadata", "comment=Dry guitar followed by Soft Lotus, Lotus Choir and Prism Drift in turn",
                    "-c:a", "libmp3lame", "-b:a", "256k", dest], check=True)
    return levels(dest)


def render(renderer, sources, work):
    output = Path(__file__).resolve().parents[2] / "docs" / "audio"
    bank = json.loads(subprocess.check_output([renderer, "--metadata"]))["presets"]
    clips = {}
    for take, bpm, filename, digest in TAKES:
        source = sources / filename
        if hashlib.sha256(source.read_bytes()).hexdigest() != digest:
            raise ValueError(f"Unexpected recording in {source}")
        folder = work / take
        folder.mkdir()
        pcm = folder / "input.s16le"
        prepare(source, pcm, take, bpm)
        # Keep the original seven README links working for the arpeggio.
        prefix = Path() if take == "arpeggio" else Path(take)
        dry = folder / "dry.wav"
        clips[prefix / "dry"] = dry
        for index, preset in enumerate(bank):
            name = preset["name"].lower().replace(" ", "-")
            reference = folder / "reference.wav"
            wet = folder / f"{name}.wav"
            subprocess.run([renderer, str(bpm), str(index), "preset", reference, wet,
                            "--reference-pcm", pcm], check=True)
            if index == 0:
                reference.rename(dry)
            elif dry_input(reference) != dry_input(dry):
                raise ValueError(f"Dry reference changed for {take}/{name}")
            clips[prefix / name] = wet
        # The dry clip needs no reverb tail.
        with wave.open(str(dry), "rb") as audio:
            frames = audio.readframes(pcm.stat().st_size // 4)
        with wave.open(str(dry), "wb") as audio:
            audio.setparams((2, 2, 48000, 0, "NONE", "not compressed"))
            audio.writeframes(frames)

    measured = {name: levels(path) for name, path in clips.items()}
    target = min(-20., min(loudness - peak - 2 for loudness, peak in measured.values()))
    gains = {name: target - level for name, (level, _) in measured.items()}
    for name, path in clips.items():
        gain = gains[name]
        dest = output / name.with_suffix(".mp3")
        dest.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", path, "-af", f"volume={gain}dB",
                        "-c:a", "libmp3lame", "-q:a", "2", dest], check=True)
        loudness, peak = levels(dest)
        print(f"{name}: {loudness:.2f} LUFS, {peak:.2f} dBTP")
        if abs(loudness - target) > .5 or peak > -1:
            raise ValueError(f"Check playback level for {name}")

    loudness, peak = render_demo(clips, gains, output)
    print(f"Demo: {loudness:.2f} LUFS, {peak:.2f} dBTP")
    if abs(loudness - target) > .5 or peak > -1:
        raise ValueError("Check playback level for the guitar demo")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        render(sys.argv[1], Path(sys.argv[2]), Path(folder))
