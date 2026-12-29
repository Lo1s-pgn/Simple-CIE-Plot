#include "cie_viewer_camera.h"

void resetChromaticityCamera(CameraState* cam, int chromaticityDiagram) {
  if (!cam) return;
  cam->orthographic = true;
  cam->orthographicView = 0;
  cam->qx = 0.0f;
  cam->qy = 0.0f;
  cam->qz = 0.0f;
  cam->qw = 1.0f;
  const int d = std::clamp(chromaticityDiagram, 0, 2);
  if (d == 1) {
    cam->distance = 6.35f;
    cam->panX = 0.08f;
    cam->panY = 0.06f;
  } else if (d == 2) {
    cam->distance = 6.2f;
    cam->panX = 0.0f;
    cam->panY = 0.0f;
  } else {
    cam->distance = 6.2f;
    cam->panX = 0.0f;
    cam->panY = -0.16f;
  }
}

void resetChromaticityVectorscopeCamera(CameraState* cam, int chromaticityDiagram) {
  resetChromaticityCamera(cam, chromaticityDiagram);
  if (!cam) return;
  constexpr float kVsMul = 7.8f / 6.2f;
  cam->distance *= kVsMul;
}

void setCameraQuaternion(CameraState* cam, Quat q) {
  if (!cam) return;
  q = normalizeQ(q);
  cam->qx = q.x;
  cam->qy = q.y;
  cam->qz = q.z;
  cam->qw = q.w;
}

void setOrthographicInspectionCamera(CameraState* cam, int viewIndex) {
  if (!cam) return;
  cam->orthographic = true;
  cam->orthographicView = ((viewIndex % 3) + 3) % 3;
  cam->distance = 6.0f;
  cam->panX = 0.0f;
  cam->panY = 0.0f;
  const float deg2rad = 3.14159265358979323846f / 180.0f;
  switch (cam->orthographicView) {
    case 0:
      setCameraQuaternion(cam, Quat{});
      break;
    case 1:
      setCameraQuaternion(cam, axisAngleQ(Vec3{0.0f, 1.0f, 0.0f}, 90.0f * deg2rad));
      break;
    case 2:
    default:
      setCameraQuaternion(cam, axisAngleQ(Vec3{1.0f, 0.0f, 0.0f}, -90.0f * deg2rad));
      break;
  }
}

