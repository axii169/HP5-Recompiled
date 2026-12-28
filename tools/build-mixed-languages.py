"""Build or refresh the mixed-language layouts from the installed archives."""
import runpy
import tempfile
from pathlib import Path

localization = runpy.run_path(str(Path(__file__).with_name("build-russian.py")))
BigArchive = localization["BigArchive"]
ResourcePack = localization["ResourcePack"]
assets = localization["ROOT"] / "assets"
frontend = "game/localised/en-us.rpk"
subtitle_tags = (b"SUB2", b"MUL2")


def metadata(data):
    rows = localization["speech_metadata_index"](data)
    return {key: tags for _, key, tags in localization["speech_metadata_records"](data, rows)}


def mix_subtitles(text_pack, voice_pack):
    source = ResourcePack(text_pack, xbox=True)
    target = ResourcePack(voice_pack, xbox=True)
    edits = {}
    for name in target.assets:
        if not name.endswith("_s.dat") or name not in source.assets:
            continue
        voice_data = target.read(name)
        source_metadata = metadata(source.read(name))
        subtitles = {}
        for key, voice_tags in metadata(voice_data).items():
            text_tags = source_metadata.get(key, {})
            merged = {tag: text_tags[tag] for tag in subtitle_tags if tag in text_tags}
            if not merged:
                continue
            if b"SUB2" in merged and b"SUB2" in voice_tags:
                merged[b"SUB2"] = voice_tags[b"SUB2"][:4] + merged[b"SUB2"][4:]
            if merged != {tag: voice_tags[tag] for tag in subtitle_tags if tag in voice_tags}:
                subtitles[key] = merged
        if subtitles:
            edits[name] = localization["rewrite_speech_metadata"](voice_data, subtitles, subtitle_tags)
    return target.rewrite(edits) if edits else None


def build(text, voice):
    output = assets / f"text-{text}-voice-{voice}"
    text_root = assets / "ru" if text == "ru" else assets
    voice_root = assets / "ru" if voice == "ru" else assets
    with tempfile.TemporaryDirectory(dir=assets, prefix="hp5-mixed-") as work:
        staging = Path(work) / "new"
        previous = Path(work) / "previous"
        staging.mkdir()
        for name in localization["ARCHIVES"]:
            with (text_root / name).open("rb") as text_file, (voice_root / name).open("rb") as voice_file:
                source = BigArchive(text_file)
                target = BigArchive(voice_file)
                replacements = {}
                for key, entry in source.entries.items():
                    if key not in target.entries or entry == target.entries[key]:
                        continue
                    if key == frontend:
                        replacements[key] = source.read(key)
                    elif key.endswith("/en-us.rpk") and "/carrousels/audio/" not in key:
                        mixed = mix_subtitles(source.read(key), target.read(key))
                        if mixed is not None:
                            replacements[key] = mixed
                if replacements:
                    print(f"{output.name}/{name}: {len(replacements)} packs", flush=True)
                    target.rewrite(staging / name, replacements)
                else:
                    localization["link_or_copy"](voice_root / name, staging / name)
        localization["link_or_copy"](voice_root / "default.xex", staging / "default.xex")
        if output.exists():
            output.rename(previous)
        try:
            staging.rename(output)
        except OSError:
            if previous.exists():
                previous.rename(output)
            raise


if __name__ == "__main__":
    for text, voice in (("ru", "en"), ("en", "ru")):
        build(text, voice)

