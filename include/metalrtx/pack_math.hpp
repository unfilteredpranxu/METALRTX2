#pragma once
#include <cstddef>

namespace metalrtx_windows {

/// Sets a column-major 4x4 matrix to the identity matrix.
void mat4_identity(float out[16]);

/// Column-major 4x4 matrix multiplication: out = a * b.
/// Reconstructed cleanly from __ZN13metalrtx_windows13mat4_multiplyEPKfS1_Pf.
/// Safe when out aliases a or b.
void mat4_multiply(const float a[16], const float b[16], float out[16]);

/// Column-major 4x4 matrix inversion via adjugate / cofactor expansion.
/// Reconstructed cleanly from __ZN13metalrtx_windows11mat4_invertEPKfPf.
/// Returns false without modifying out if determinant is zero or NaN.
bool mat4_invert(const float m[16], float out[16]);

/// Clamp float matching settings_load():
/// returns fallback when val is NaN or Inf, otherwise min(val, max_val).
float sanitize_setting_float(float val, float max_val, float fallback);

} // namespace metalrtx_windows
