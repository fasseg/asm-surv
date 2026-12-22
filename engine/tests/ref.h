/* Scalar reference kernels, also the compiler baseline for bench. */
#ifndef REF_H
#define REF_H
#include "engine.h"
void ref_transforms_build(const eng_transforms *t, float *restrict out, uint64_t begin, uint64_t end);
uint64_t ref_cull_spheres(const eng_spheres *s, const float planes[24], uint64_t begin, uint64_t end, uint32_t *restrict out);
void ref_sincos(const float *restrict a, float *restrict s, float *restrict c, uint64_t n);
void ref_mat4_mul(float *restrict out, const float *restrict a, const float *restrict b);
#endif
