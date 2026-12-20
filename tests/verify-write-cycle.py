"""Independently verify all five R93 stages against the immutable post-tag copy."""
from collections import Counter
from pathlib import Path
import runpy
import sys

reader = runpy.run_path(str(Path(__file__).with_name("verify-runner-physical-tags.py")))
KEY = "DISCOGGER_QA_CYCLE"


def check(ok, reason):
    if not ok:
        raise AssertionError(reason)


def tail(data):
    pos = 4
    while True:
        last = data[pos] & 128
        pos += 4 + int.from_bytes(data[pos + 1:pos + 4], "big")
        if last:
            return data[pos:]


def verify(before, after, ext, phase):
    check(phase in range(5), "unknown cycle phase")
    if phase == 0:
        check(before == after, "cancel modified bytes")
    values = ["First"] if phase == 1 else ["Revised"] if phase == 2 else []
    if ext == "mp3":
        for fn in ("verify_original_mp3_extended_header", "verify_original_mp3_standard_text",
                   "verify_original_mp3_other_frames"):
            reader[fn](before, after)
        for fn in ("id3_audio_payload", "id3_apic_frames"):
            check(reader[fn](before) == reader[fn](after), fn)
        fields = Counter(reader["id3_txxx_values"](before))
        check(not any(k.upper() == KEY for k, _ in fields), "cycle collision")
        fields.update((KEY, v) for v in values)
        check(fields == Counter(reader["id3_txxx_values"](after)), "MP3 cycle field drift")
    elif ext == "flac":
        first, second = map(reader["flac_blocks"], (before, after))
        reader["verify_original_flac_blocks"](first, second)
        check(tail(before) == tail(after), "audio changed")
        expected, observed = map(reader["single_flac_vorbis_fields"], (first, second))
        check(KEY not in expected, "cycle collision")
        if phase == 1:
            values.append("Second")
        if values:
            expected[KEY] = [value.encode() for value in values]
        def counts(fields):
            return {k: Counter(v) for k, v in fields.items()}
        check(counts(expected) == counts(observed), "FLAC cycle field drift")
    else:
        raise ValueError(ext)


def picture(block):
    pos = 4
    for _ in range(2):
        pos += 4 + int.from_bytes(block[pos:pos + 4], "big")
    pos += 16
    size = int.from_bytes(block[pos:pos + 4], "big")
    data = block[pos + 4:]
    check(size == len(data) and size > 0, "invalid FLAC image length")
    return int.from_bytes(block[:4], "big"), data


def verify_final(folder):
    before = (folder / "partial.baseline").read_bytes()
    after = (folder / "synthetic-metadata.mp3").read_bytes()
    for fn in ("verify_original_mp3_extended_header", "verify_original_mp3_standard_text",
               "verify_original_mp3_other_frames"):
        reader[fn](before, after)
    for fn in ("id3_audio_payload", "id3_apic_frames"):
        check(reader[fn](before) == reader[fn](after), fn)
    expected = Counter(reader["id3_txxx_values"](before))
    expected[("DISCOGGER_QA_PARTIAL", "FIRST")] += 1
    check(expected == Counter(reader["id3_txxx_values"](after)), "partial MP3 delta mismatch")
    before = (folder / "cycle.flac.baseline").read_bytes()
    check((folder / "observation-pre-commit.flac").read_bytes() == before,
          "precommit interruption changed FLAC")
    for name, icon in (("observation-post-commit.flac", False), ("synthetic-embedded.flac", True)):
        verify_images(before, (folder / name).read_bytes(),
                      (folder / "cycle-sdk-icon.png").read_bytes() if icon else None)
    print("R93_PARTIAL_MP3_AND_EMBEDDED_FLAC_READBACK=PASS")


def verify_images(before, after, icon):
    check(tail(before) == tail(after), "embedded artwork changed audio")
    first, second = map(reader["flac_blocks"], (before, after))
    original, updated = map(reader["single_flac_vorbis_fields"], (first, second))
    check({k: Counter(v) for k, v in original.items()} == {k: Counter(v) for k, v in updated.items()},
          "embedded artwork changed tags")
    covers = list(map(picture, first.pop(6)))
    check(len(covers) == 1 and covers[0][0] == 3, "unexpected source covers")
    actual = list(map(picture, second.pop(6)))
    if icon is not None:
        print("R93_FLAC_PICTURE_TYPES", sorted(kind for kind, _ in actual))
        icons = [(kind, data) for kind, data in actual if kind in (1, 2)]
        check(len(icons) == 1 and icons[0][1] == icon,
              "physical icon differs from SDK readback")
        check(icon.startswith(b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR")
              and icon[16:24] == (32).to_bytes(4, "big") * 2,
              "expected 32x32 PNG file icon")
        actual.remove(icons[0])
    check(Counter(actual) == Counter([covers[0], (4, covers[0][1])]),
          "embedded front/back image mismatch")
    reader["verify_original_flac_blocks"](first, second)


if __name__ == "__main__":
    if sys.argv[2] == "final":
        verify_final(Path(sys.argv[1]))
        raise SystemExit(0)
    folder, phase = Path(sys.argv[1]), int(sys.argv[2])
    for ext in ("mp3", "flac"):
        before = (folder / ("cycle." + ext + ".baseline")).read_bytes()
        after = (folder / ("cycle." + ext)).read_bytes()
        verify(before, after, ext, phase)
        for corrupted in (after[:-1], after + b"x"):
            try:
                verify(before, corrupted, ext, phase)
            except AssertionError:
                continue
            raise AssertionError("corrupt payload accepted")
    print("R93_CYCLE_READBACK=PASS phase=" + str(phase))
