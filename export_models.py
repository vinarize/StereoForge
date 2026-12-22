"""Makes the extra depth models StereoForge can use, as ONNX files in models\\.

  yolo26n_depth.onnx         Ultralytics YOLO26n depth (AGPL-3.0), 768 x 768
  yolo26s_depth.onnx         Ultralytics YOLO26s depth (AGPL-3.0), 768 x 768
  zipdepth_672x384.onnx      ZipDepth (MIT, University of Bologna), 672 x 384
  zipdepth_1024x576.onnx     ZipDepth HD, 1024 x 576

(The StereoForge release zip already has the ZipDepth models; this makes them
again if they're missing.)

Run export_models.bat (it installs what this needs first). Safe to run again:
models that are already there are skipped.
"""
import os
import shutil
import sys
import traceback

ROOT = os.path.dirname(os.path.abspath(__file__))
MODELS = os.path.join(ROOT, "models")
WORK = os.path.join(ROOT, "export_work")
os.makedirs(MODELS, exist_ok=True)
os.makedirs(WORK, exist_ok=True)
os.chdir(WORK)   # Ultralytics downloads its weights into the working folder

failed = []


def yolo(size):
    dst = os.path.join(MODELS, f"yolo26{size}_depth.onnx")
    if os.path.exists(dst):
        print(f"{dst} already there")
        return
    from ultralytics import YOLO
    print(f"\n=== YOLO26{size} depth ===")
    model = YOLO(f"yolo26{size}-depth.pt")   # downloaded from Ultralytics on first use
    out = model.export(format="onnx", imgsz=768, opset=17, simplify=True, device="cpu")
    shutil.move(str(out), dst)
    print(f"Saved {dst}")


def zipdepth():
    sizes = ((672, 384), (1024, 576))
    todo = [(w, h) for w, h in sizes if not os.path.exists(os.path.join(MODELS, f"zipdepth_{w}x{h}.onnx"))]
    if not todo:
        print("ZipDepth models already there")
        return
    import subprocess
    import urllib.request
    import zipfile
    print("\n=== ZipDepth ===")
    src = os.path.join(WORK, "ZipDepth-main")
    if not os.path.isdir(src):
        zip_path = os.path.join(WORK, "zipdepth.zip")
        urllib.request.urlretrieve("https://github.com/fabiotosi92/ZipDepth/archive/refs/heads/main.zip", zip_path)
        with zipfile.ZipFile(zip_path) as z:
            z.extractall(WORK)
    for w, h in todo:
        dst = os.path.join(MODELS, f"zipdepth_{w}x{h}.onnx")
        # Fixed sizes: the model's global pooling is baked in for one picture size.
        subprocess.check_call([sys.executable, os.path.join(src, "scripts", "export.py"),
                               "--ckpt", os.path.join(src, "checkpoints", "zipdepth_base.pth"),
                               "--format", "onnx", "--width", str(w), "--height", str(h), "--output", dst])
        for leftover in (dst.replace(".onnx", "_raw.onnx"), dst.replace(".onnx", "_raw.onnx.data")):
            if os.path.exists(leftover):
                os.remove(leftover)
        print(f"Saved {dst}")
    shutil.copy(os.path.join(src, "LICENSE"), os.path.join(MODELS, "ZipDepth_LICENSE.txt"))


for name, job in (("YOLO26n depth", lambda: yolo("n")), ("YOLO26s depth", lambda: yolo("s")), ("ZipDepth", zipdepth)):
    try:
        job()
    except Exception:
        traceback.print_exc()
        failed.append(name)

print()
if failed:
    print("FAILED: " + ", ".join(failed) + ". Copy the error text above and send it to Claude.")
    sys.exit(1)
print("All done. Pick the models in StereoForge's tray menu under Depth model.")
