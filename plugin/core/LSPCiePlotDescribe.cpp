#include "LSPCiePlotDescribe.h"

#include "LSPCiePlotConstants.h"

#include <map>
#include <string>

#include "color/ColorManagement.h"
#include "ofxsImageEffect.h"
#include "ofxsParam.h"

#include "version_gen.h"

using namespace OFX;

void describeCiePlotInContext(ImageEffectDescriptor& d, ContextEnum ) {
#if defined(CIE_PLOT_HAS_CUDA)
    d.setSupportsCudaRender(true);
    d.setSupportsCudaStream(true);
#endif
#if defined(__APPLE__)
    d.setSupportsMetalRender(true);
#endif

    ClipDescriptor* src = d.defineClip(kOfxImageEffectSimpleSourceClipName);
    src->setLabel("Input");
    src->addSupportedComponent(ePixelComponentRGBA);
    src->setTemporalClipAccess(false);
    src->setSupportsTiles(false);

    ClipDescriptor* dst = d.defineClip(kOfxImageEffectOutputClipName);
    dst->addSupportedComponent(ePixelComponentRGBA);
    dst->setSupportsTiles(false);

    auto tooltipFor = [](const std::string& name) -> const char* {
      static const std::map<std::string, const char*> kHints = {
          {"openCubeViewer", "Open the live chromaticity viewer. Close it or press Esc to disconnect."},
          {"cubeViewerQuality", "Point cloud density: Low / Medium / High (higher = heavier)."},
          {"cubeViewerOverflowHighlightColor", "Color for out-of-range / overflow samples."},
          {"cubeViewerBackgroundColor", "Background behind the plot."},
          {"cubeViewerChromaticityInputPrimaries", "Working space (primaries) for chromaticity."},
          {"cubeViewerChromaticityInputTransfer", "Transfer curve before linear decode."},
          {"cubeViewerPerformanceMode", "Fewer viewer updates during playback (saves CPU)."},
          {"supportWebsite", "Open the GitHub project page."},
          {"supportReportIssue", "Open GitHub Issues."},
          {"supportOpenLog", "Open CiePlot.log in the LSP support folder for your OS."},
      };
      auto it = kHints.find(name);
      return it == kHints.end() ? nullptr : it->second;
    };

    auto* grpSettings = d.defineGroupParam("grp_settings");
    grpSettings->setLabel("SETTINGS");
    grpSettings->setOpen(true);

    auto* openCubeViewer = d.definePushButtonParam("openCubeViewer");
    openCubeViewer->setLabel("Open Chromaticity Viewer");
    openCubeViewer->setParent(*grpSettings);
    if (const char* hint = tooltipFor("openCubeViewer")) openCubeViewer->setHint(hint);

    auto* grpCubeViewerChromaticityCm = d.defineGroupParam("grp_cube_viewer_chromaticity_cm");
    grpCubeViewerChromaticityCm->setLabel("Input");
    grpCubeViewerChromaticityCm->setOpen(true);
    grpCubeViewerChromaticityCm->setEnabled(true);
    grpCubeViewerChromaticityCm->setParent(*grpSettings);

    auto* cubeViewerChromaticityInputPrimaries = d.defineChoiceParam("cubeViewerChromaticityInputPrimaries");
    cubeViewerChromaticityInputPrimaries->setLabel("Gamut");
    for (std::size_t i = 0; i < WorkshopColor::primariesCount(); ++i) {
      cubeViewerChromaticityInputPrimaries->appendOption(WorkshopColor::primariesDefinition(i).label);
    }
    cubeViewerChromaticityInputPrimaries->setDefault(
        WorkshopColor::primariesChoiceIndex(WorkshopColor::ColorPrimariesId::DavinciWideGamut));
    cubeViewerChromaticityInputPrimaries->setParent(*grpCubeViewerChromaticityCm);
    if (const char* hint = tooltipFor("cubeViewerChromaticityInputPrimaries")) cubeViewerChromaticityInputPrimaries->setHint(hint);

    auto* cubeViewerChromaticityInputTransfer = d.defineChoiceParam("cubeViewerChromaticityInputTransfer");
    cubeViewerChromaticityInputTransfer->setLabel("Transfer Function");
    for (std::size_t i = 0; i < WorkshopColor::transferFunctionCount(); ++i) {
      cubeViewerChromaticityInputTransfer->appendOption(WorkshopColor::transferFunctionDefinition(i).label);
    }
    cubeViewerChromaticityInputTransfer->setDefault(
        WorkshopColor::transferFunctionChoiceIndex(WorkshopColor::TransferFunctionId::DavinciIntermediate));
    cubeViewerChromaticityInputTransfer->setParent(*grpCubeViewerChromaticityCm);
    if (const char* hint = tooltipFor("cubeViewerChromaticityInputTransfer")) cubeViewerChromaticityInputTransfer->setHint(hint);

    auto* grpCubeViewer = d.defineGroupParam("grp_cube_viewer");
    grpCubeViewer->setLabel("Viewer");
    grpCubeViewer->setOpen(true);
    grpCubeViewer->setParent(*grpSettings);

    auto* cubeViewerPerformanceMode = d.defineBooleanParam("cubeViewerPerformanceMode");
    cubeViewerPerformanceMode->setLabel("Performance mode");
    cubeViewerPerformanceMode->setDefault(false);
    cubeViewerPerformanceMode->setParent(*grpCubeViewer);
    if (const char* hint = tooltipFor("cubeViewerPerformanceMode")) cubeViewerPerformanceMode->setHint(hint);

    auto* cubeViewerQuality = d.defineChoiceParam("cubeViewerQuality");
    cubeViewerQuality->setLabel("Viewer Quality");
    cubeViewerQuality->appendOption("Low");
    cubeViewerQuality->appendOption("Medium");
    cubeViewerQuality->appendOption("High");
    cubeViewerQuality->setDefault(0);
    cubeViewerQuality->setParent(*grpCubeViewer);
    if (const char* hint = tooltipFor("cubeViewerQuality")) cubeViewerQuality->setHint(hint);

    // encore utile IPC
    auto* cubeViewerOverflowHighlightColor = d.defineRGBParam("cubeViewerOverflowHighlightColor");
    cubeViewerOverflowHighlightColor->setLabel("Highlight Color");
    cubeViewerOverflowHighlightColor->setDefault(1.0, 0.0, 0.0);
    cubeViewerOverflowHighlightColor->setRange(0.0, 0.0, 0.0, 1.0, 1.0, 1.0);
    cubeViewerOverflowHighlightColor->setDisplayRange(0.0, 0.0, 0.0, 1.0, 1.0, 1.0);
    cubeViewerOverflowHighlightColor->setIsSecret(true);
    cubeViewerOverflowHighlightColor->setEnabled(false);
    if (const char* hint = tooltipFor("cubeViewerOverflowHighlightColor")) cubeViewerOverflowHighlightColor->setHint(hint);

    auto* cubeViewerBackgroundColor = d.defineRGBParam("cubeViewerBackgroundColor");
    cubeViewerBackgroundColor->setLabel("Viewer Background");
    cubeViewerBackgroundColor->setDefault(0.0, 0.0, 0.0);
    cubeViewerBackgroundColor->setRange(0.0, 0.0, 0.0, 1.0, 1.0, 1.0);
    cubeViewerBackgroundColor->setDisplayRange(0.0, 0.0, 0.0, 1.0, 1.0, 1.0);
    cubeViewerBackgroundColor->setIsSecret(true);
    cubeViewerBackgroundColor->setEnabled(false);
    if (const char* hint = tooltipFor("cubeViewerBackgroundColor")) cubeViewerBackgroundColor->setHint(hint);

    auto* cubeViewerHighlightNegatives = d.defineBooleanParam("cubeViewerHighlightNegatives");
    cubeViewerHighlightNegatives->setLabel("cubeViewerHighlightNegatives");
    cubeViewerHighlightNegatives->setDefault(true);
    cubeViewerHighlightNegatives->setIsSecret(true);
    cubeViewerHighlightNegatives->setEnabled(false);
    cubeViewerHighlightNegatives->setParent(*grpCubeViewer);

    auto* grpSupportRoot = d.defineGroupParam("grp_support_root");
    grpSupportRoot->setLabel("SUPPORT");
    grpSupportRoot->setOpen(false);

    auto* supportCreditsLabel = d.defineStringParam("supportCreditsLabel");
    supportCreditsLabel->setLabel("Credits");
    supportCreditsLabel->setDefault(std::string("Made by Loïs Plagnard — LSP - Simple CIE Plot ") + PLUGIN_VERSION_STR);
    supportCreditsLabel->setStringType(eStringTypeLabel);
    supportCreditsLabel->setAnimates(false);
    supportCreditsLabel->setEnabled(false);
    supportCreditsLabel->setParent(*grpSupportRoot);

    auto* supportWebsite = d.definePushButtonParam("supportWebsite");
    supportWebsite->setLabel("Help");
    supportWebsite->setParent(*grpSupportRoot);
    if (const char* hint = tooltipFor("supportWebsite")) supportWebsite->setHint(hint);

    auto* supportReportIssue = d.definePushButtonParam("supportReportIssue");
    supportReportIssue->setLabel("Report a bug");
    supportReportIssue->setParent(*grpSupportRoot);
    if (const char* hint = tooltipFor("supportReportIssue")) supportReportIssue->setHint(hint);

    auto* supportOpenLog = d.definePushButtonParam("supportOpenLog");
    supportOpenLog->setLabel("Open Log");
    supportOpenLog->setParent(*grpSupportRoot);
    if (const char* hint = tooltipFor("supportOpenLog")) supportOpenLog->setHint(hint);

}
