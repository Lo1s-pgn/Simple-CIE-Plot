#pragma once

#include <string>

#include "cie_viewer_gl_api.h"
#include "cie_viewer_math.h"
#include "cie_viewer_payload.h"
#include "cie_viewer_resident.h"
#include "color/ColorManagement.h"

namespace cie_viewer {

struct AppState {
  CameraState cam;
  Quat modelOrientation;
  int orientAxisLock = 0;
  double orientAxisFeedbackUntil = 0.0;
  double slowFeedbackUntil = 0.0;
  double speedFeedbackUntil = 0.0;
  bool leftDown = false;
  bool panMode = false;
  bool shiftPanGesture = false;
  bool rollMode = false;
  bool zoomMode = false;
  float panVelocityX = 0.0f;
  float panVelocityY = 0.0f;
  int rollDirection = 1;
  double rollFeedbackUntil = 0.0;
  double lastX = 0.0;
  double lastY = 0.0;
  double lastClick = -10.0;
  bool keepOnTop = true;
  bool appliedTopmost = false;
  bool diagTransitions = false;
  ViewerGpuCapabilities gpuCaps;
  ComputeSessionState computeSession;
  std::string lastDrawSourceLabel;
  std::string lastOverlayComputeReason;
  std::string lastInputComputeReason;
  bool shiftHeld = false;
  bool ctrlHeld = false;
  bool altHeld = false;
  bool superHeld = false;
  bool rollKeyHeld = false;
  double lastHoverActivationAttempt = -10.0;
  bool cieUiSeeded = false;
  bool cieShowInputTriangle = true;
  bool cieShowReferenceTriangle = false;
  bool cieShowPlanckianLocus = true;
  bool cieHighlightNegativeValues = false;
  int cieOverlayPrimaries =
      WorkshopColor::primariesChoiceIndex(WorkshopColor::ColorPrimariesId::Rec709);
  bool cieHighlightAppliedInMesh = false;
  float viewerPointSize = 1.1f;
  float viewerDotBrightness = 2.5f;
  float cieDotBrightnessAppliedInMesh = 2.5f;
  bool cieShowDiagramGrid = true;
  bool cieShowWavelengthLabels = false;
  int cieChromaticityDiagram = 0;
  int cieChromaticityDiagramAppliedInMesh = 0;
  ResidentState residentState{};
};

}

