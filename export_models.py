"""Makes the extra depth models StereoForge can use, as ONNX files in models\\.

  yolo26n_depth.onnx         Ultralytics YOLO26n depth (AGPL-3.0), 768 x 768
  yolo26s_depth.onnx         Ultralytics YOLO26s depth (AGPL-3.0), 768 x 768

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


for name, job in (("YOLO26n depth", lambda: yolo("n")), ("YOLO26s depth", lambda: yolo("s"))):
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
