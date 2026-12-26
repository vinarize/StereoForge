# AI gap fill: training scripts

How `models/gapnet.bin` (used by `shaders/gapnet.hlsl`) is made. The paths at the top of each script point at
the machine it was first trained on; change them to yours.

1. `prep.py`: for each collected frame (`training/<game>/*.jpg`, from Tools > Collect training frames), runs
   ZipDepth for a depth map and skips flat or black frames.
2. `train.py`: the network learns to redraw a strip of real background blanked out just past a near object's
   edge (where a 3D gap opens), starting from a background-side stretch. `python train.py <seconds> <total steps>`;
   it saves and resumes its checkpoint.
3. `export.py <checkpoint> gapnet.bin`: packs the weights in the layout the shader reads.

`gapnet.py` is the network (about 73k parameters). Weights trained on your own game and video frames are for
your own use: train on openly licensed pictures before sharing a model.
