"""Sound files: join and convert WAV to M4A (phone) and MP3 (box), shift the pitch, cut long recordings."""
from __future__ import annotations

import io
import uuid
import wave
from pathlib import Path


def pieces(samples, rate: int = 16000, longest: float = 60, search: float = 15) -> list:
    """Cut a long recording (NumPy array, mono) for a speech recognition that only takes short ones. Each piece is at most
    `longest` seconds and ends at the quietest moment of its last `search` seconds, so that no word is cut in half."""
    import numpy as np
    out, start, most, frame = [], 0, int(longest * rate), rate // 50
    while len(samples) - start > most:
        tail = samples[start + most - int(search * rate):start + most]
        tail = tail[:len(tail) // frame * frame].reshape(-1, frame).astype(np.float64)
        loud = np.convolve((tail ** 2).mean(axis=1), np.ones(15), "valid")   # over 0.3 s: a pause, not the gap in a "t"
        end = start + most - int(search * rate) + (int(loud.argmin()) + 7) * frame
        out.append(samples[start:end])
        start = end
    return [*out, samples[start:]]


def wav_to_m4a(srcs: list[Path], dst: Path) -> None:
    import av
    tmp = dst.with_name(f"{dst.stem}.{uuid.uuid4().hex[:8]}.tmp.m4a")
    with av.open(str(tmp), "w", format="ipod") as out:
        st = None
        for src in srcs:
            with av.open(str(src)) as inp:
                ins = inp.streams.audio[0]
                if st is None:
                    st = out.add_stream("aac", rate=ins.rate)
                    st.bit_rate = 64000
                    st.layout = "mono"
                # one for each part: another voice may have stepped in, with another rate
                resampler = av.AudioResampler(format="fltp", layout="mono", rate=st.rate)
                for frame in inp.decode(ins):
                    frame.pts = None
                    for f in resampler.resample(frame):
                        for pkt in st.encode(f):
                            out.mux(pkt)
                for f in resampler.resample(None):
                    for pkt in st.encode(f):
                        out.mux(pkt)
        for pkt in st.encode(None):
            out.mux(pkt)
    tmp.replace(dst)  # parts are polled while being written: never serve a half-written file


def m4a_to_wav(src: Path, dst: Path) -> None:
    """For a computer that only plays that."""
    import av
    import wave
    with av.open(str(src)) as inp, wave.open(str(dst), "wb") as out:
        ins = inp.streams.audio[0]
        out.setparams((1, 2, ins.rate, 0, "NONE", None))
        resampler = av.AudioResampler(format="s16", layout="mono", rate=ins.rate)
        for frame in (*inp.decode(ins), None):
            for f in resampler.resample(frame):
                out.writeframes(f.to_ndarray().tobytes())


def wav_to_mp3(src: Path, dst: Path, kbps: int = 40) -> Path:
    """Part of an answer for the box: MP3 mono is ~12x smaller than WAV (matters with weak Wi-Fi)."""
    import av
    if dst.exists() and dst.stat().st_mtime >= src.stat().st_mtime:
        return dst
    # own name for every call: if the box breaks off and asks again at once, two requests encode at the same time
    tmp = dst.with_name(f"{dst.stem}.{uuid.uuid4().hex[:8]}.tmp.mp3")
    with av.open(str(src)) as inp, av.open(str(tmp), "w", format="mp3") as out:
        ins = inp.streams.audio[0]
        st = out.add_stream("libmp3lame", rate=ins.rate)
        st.bit_rate = kbps * 1000
        st.layout = "mono"
        resampler = av.AudioResampler(format="s16p", layout="mono", rate=ins.rate)
        for frame in inp.decode(ins):
            frame.pts = None
            for f in resampler.resample(frame):
                for pkt in st.encode(f):
                    out.mux(pkt)
        for f in resampler.resample(None):
            for pkt in st.encode(f):
                out.mux(pkt)
        for pkt in st.encode(None):
            out.mux(pkt)
    tmp.replace(dst)
    return dst


def pitch_wav(data: bytes, factor: float) -> bytes:
    """Shift the pitch by `factor`, the length stays (asetrate + atempo), only 16-bit mono."""
    import av
    import av.filter
    import numpy as np
    with wave.open(io.BytesIO(data)) as r:
        if r.getnchannels() != 1 or r.getsampwidth() != 2:
            return data
        rate = r.getframerate()
        pcm = r.readframes(r.getnframes())
    g = av.filter.Graph()
    chain = [g.add_abuffer(format="s16", sample_rate=rate, layout="mono"),
             g.add("asetrate", str(int(rate * factor))),
             g.add("aresample", str(rate)),
             g.add("atempo", f"{1 / factor:.4f}"),
             g.add("aformat", f"sample_fmts=s16:sample_rates={rate}:channel_layouts=mono"),
             g.add("abuffersink")]
    for a, b in zip(chain, chain[1:]):
        a.link_to(b)
    g.configure()
    out: list[bytes] = []

    def drain() -> None:
        while True:
            try:
                out.append(g.pull().to_ndarray().tobytes())
            except (av.BlockingIOError, av.EOFError):
                return

    samples = np.frombuffer(pcm, dtype="<i2").reshape(1, -1)
    for i in range(0, samples.shape[1], 4096):
        fr = av.AudioFrame.from_ndarray(np.ascontiguousarray(samples[:, i:i + 4096]), format="s16", layout="mono")
        fr.sample_rate = rate
        g.push(fr)
        drain()
    g.push(None)
    drain()
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(b"".join(out))
    return buf.getvalue()
