

#pragma once

#include <algorithm>
#include <cmath>

struct CameraState {
  float qx = 0.0f;
  float qy = 0.0f;
  float qz = 0.0f;
  float qw = 1.0f;
  float distance = 6.0f;
  float panX = 0.0f;
  float panY = 0.03f;
  bool orthographic = false;
  int orthographicView = -1;
};

struct Vec3 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

struct Quat {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
  float w = 1.0f;
};

inline float clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

constexpr float kMinCameraDistance = 0.008f;
constexpr float kMaxCameraDistance = 100.0f;
constexpr float kMinOrthoHalfHeight = 0.25f;
constexpr float kViewerFovYDegrees = 28.0f;

inline float tanHalfFovDegrees(float fovyDegrees) {
  return std::tan(fovyDegrees * 0.5f * 3.14159265358979323846f / 180.0f);
}

inline float minCameraDistanceForView(const CameraState& cam, float fovyDegrees = kViewerFovYDegrees) {
  if (!cam.orthographic) return kMinCameraDistance;
  const float tanHalfFovy = tanHalfFovDegrees(fovyDegrees);
  if (tanHalfFovy <= 1e-6f) return kMinCameraDistance;
  return std::max(kMinCameraDistance, kMinOrthoHalfHeight / tanHalfFovy);
}

inline float computeTightZoomBlend(float distance) {
  return clampf((1.75f - distance) / 1.20f, 0.0f, 1.0f);
}

inline float shiftPrecisionFactor() {
  return 0.22f;
}

inline float clamp01(float v) {
  return clampf(v, 0.0f, 1.0f);
}

inline float length3(Vec3 v) {
  return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

inline Vec3 normalize3(Vec3 v) {
  const float len = length3(v);
  if (len <= 1e-8f) return Vec3{};
  const float inv = 1.0f / len;
  return Vec3{v.x * inv, v.y * inv, v.z * inv};
}

inline Quat normalizeQ(Quat q) {
  const float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  if (len <= 1e-8f) return Quat{};
  const float inv = 1.0f / len;
  return Quat{q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

inline Quat axisAngleQ(Vec3 axis, float radians) {
  const Vec3 n = normalize3(axis);
  const float h = radians * 0.5f;
  const float s = std::sin(h);
  return normalizeQ(Quat{n.x * s, n.y * s, n.z * s, std::cos(h)});
}

inline void quatToMatrix(Quat q, float out16[16]) {
  q = normalizeQ(q);
  const float xx = q.x * q.x;
  const float yy = q.y * q.y;
  const float zz = q.z * q.z;
  const float xy = q.x * q.y;
  const float xz = q.x * q.z;
  const float yz = q.y * q.z;
  const float wx = q.w * q.x;
  const float wy = q.w * q.y;
  const float wz = q.w * q.z;
  out16[0] = 1.0f - 2.0f * (yy + zz);
  out16[1] = 2.0f * (xy + wz);
  out16[2] = 2.0f * (xz - wy);
  out16[3] = 0.0f;
  out16[4] = 2.0f * (xy - wz);
  out16[5] = 1.0f - 2.0f * (xx + zz);
  out16[6] = 2.0f * (yz + wx);
  out16[7] = 0.0f;
  out16[8] = 2.0f * (xz + wy);
  out16[9] = 2.0f * (yz - wx);
  out16[10] = 1.0f - 2.0f * (xx + yy);
  out16[11] = 0.0f;
  out16[12] = 0.0f;
  out16[13] = 0.0f;
  out16[14] = 0.0f;
  out16[15] = 1.0f;
}

