// Close-up depth (crop pass): the depth model runs a second time on a crop
// around the nearest large subject, so that part of the depth map has about
// twice the detail (ears, fingers, hair). The crop's depth is fitted to the
// main depth map where they overlap, and blended in with a soft border.
#pragma once
#include <vector>

struct CropRect { float x = 0.25f, y = 0.25f, w = 0.5f, h = 0.5f; };   // fractions of the picture

// Where to put the crop: around the nearest large subject in the depth map
// (0 far .. 1 near), with a little room above it for the head.
CropRect ChooseCrop(const float* depth, int w, int h, float size);

// Moves the crop smoothly towards a new place (no jumping every frame).
CropRect GlideCrop(const CropRect& from, const CropRect& to, float amount);

// Straight line y = a x + b through (x, y), robust to outliers: least squares,
// three times without the 20% that fit worst. corr: correlation of the rest.
bool RobustLine(const std::vector<float>& x, const std::vector<float>& y, float& a, float& b, float& corr);

// Fits the crop's raw depth (cw x ch, bigger = nearer) to the main depth map
// (fw x fh, 0..1) inside the crop, and writes the crop's depth on the main
// map's scale into out. False if they don't agree well enough to use.
bool FitCropDepth(const float* cropRaw, int cw, int ch, const float* full, int fw, int fh,
                  const CropRect& r, std::vector<float>& out, float& corr);
