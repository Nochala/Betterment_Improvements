#pragma once

namespace Main::Display
{
    void UpdateTimecycleEffects(bool vignetteEnabled, bool bloomEnabled, bool chromaticAberrationEnabled,
        bool filmGrainEnabled, int colorCorrectionReduction);
    void UpdateScreenSpaceShadows(bool disabled);
    void UpdateCompositeDithering(bool enabled);
    void InitializeCameraFovOffset(bool modEnabled, float cameraFovOffset);
    void ApplyCameraFovOffset(float offset);
    void ReportCameraStartupStatus();
    void UpdateCameraFovDiagnostics();
    void ShutdownCamera();
}
