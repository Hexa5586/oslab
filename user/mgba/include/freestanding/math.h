/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_MGBA_MATH_H
#define OSLAB_MGBA_MATH_H
#define INFINITY (__builtin_inff())
#define NAN (__builtin_nanf(""))
#define isfinite(value) __builtin_isfinite(value)
#define isnan(value) __builtin_isnan(value)
#define isinf(value) __builtin_isinf(value)
#define fabs(value) __builtin_fabs(value)
#define fabsf(value) __builtin_fabsf(value)
double floor(double value);
double ceil(double value);
double sqrt(double value);
double pow(double base, double exponent);
float floorf(float value);
float ceilf(float value);
float sqrtf(float value);
float powf(float base, float exponent);
float cosf(float value);
float sinf(float value);
float exp2f(float value);
#endif
