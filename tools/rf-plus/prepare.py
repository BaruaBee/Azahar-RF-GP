"""Extract the four vendor components from a pinned, unmodified RF APK."""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED


def prepare(source, out, expected):
    if hashlib.sha256(source.read_bytes()).hexdigest() != expected.lower():
        raise ValueError("RF APK digest mismatch")
    abi = "arm64-v8a"
    out.mkdir(exist_ok=True, parents=True)
    with ZipFile(source) as apk:
        metadata = apk.read("assets/gpu_driver/meta.json")
        driver = json.loads(metadata)["libraryName"]
        if driver != "libvulkan_freedreno.so":
            raise ValueError("Review the GPU driver name for this release")
        with ZipFile(out / "gpu.zip", "w", ZIP_DEFLATED) as gpu:
            gpu.writestr("meta.json", metadata)
            gpu.writestr(driver, apk.read(f"lib/{abi}/{driver}"))
        for folder, name in (("runtime", "librashader.so"),
                             ("runtime", "libc++_shared.so"),
                             ("prebuilt", "libVkLayer_khronos_validation.so")):
            dest = out / folder / abi / name
            dest.parent.mkdir(exist_ok=True, parents=True)
            dest.write_bytes(apk.read(f"lib/{abi}/{name}"))
    print("Verified RF APK and extracted", json.loads(metadata)["name"])


if __name__ == "__main__":
    args = argparse.ArgumentParser()
    args.add_argument("source", type=Path)
    args.add_argument("out", type=Path)
    args.add_argument("--sha256", required=True)
    options = args.parse_args()
    prepare(options.source, options.out, options.sha256)
