#pragma once

#include "cie_viewer_math.h"


void resetChromaticityCamera(CameraState* cam, int chromaticityDiagram);
void resetChromaticityVectorscopeCamera(CameraState* cam, int chromaticityDiagram);
void setCameraQuaternion(CameraState* cam, Quat q);
void setOrthographicInspectionCamera(CameraState* cam, int viewIndex);

