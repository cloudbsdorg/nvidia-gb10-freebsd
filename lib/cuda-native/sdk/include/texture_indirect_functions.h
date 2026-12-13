/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <texture_indirect_functions.h> - cuda-native SDK (Track #2380, #2433).
 * The CUDA runtime wrapper of clang includes this header by name.
 *
 * The texture-object API of the CUDA Programming Guide, "Texture Object
 * API": the template functions that read a texture through a
 * cudaTextureObject_t.  Each returns the texel in the type T asked for,
 * or writes it through a pointer.  clang's own texture intrinsics (included
 * by its wrapper before this header) supply __nv_tex_surf_handler, which
 * the functions call with the name of the fetch operation; nothing here
 * issues a texture instruction itself.
 *
 * Declared: tex1Dfetch (integer index), tex1D, tex2D and tex3D (normalized
 * or unnormalized float coordinates, as the texture object says).  The
 * layered, cubemap, level-of-detail, gradient and gather forms are not yet
 * declared.
 */
#ifndef CUDA_NATIVE_TEXTURE_INDIRECT_FUNCTIONS_H_
#define CUDA_NATIVE_TEXTURE_INDIRECT_FUNCTIONS_H_

#if defined(__cplusplus) && defined(__CUDA__) && defined(__nv_tex_surf_handler)

template <class T>
static __device__ void tex1Dfetch(T *ptr, cudaTextureObject_t texObject, int x)
{
	__nv_tex_surf_handler("__tex1Dfetch_v2", ptr, texObject, x);
}

template <class T>
static __device__ T tex1Dfetch(cudaTextureObject_t texObject, int x)
{
	T ret;

	tex1Dfetch(&ret, texObject, x);
	return ret;
}

template <class T>
static __device__ void tex1D(T *ptr, cudaTextureObject_t texObject, float x)
{
	__nv_tex_surf_handler("__tex1D_v2", ptr, texObject, x);
}

template <class T>
static __device__ T tex1D(cudaTextureObject_t texObject, float x)
{
	T ret;

	tex1D(&ret, texObject, x);
	return ret;
}

template <class T>
static __device__ void tex2D(T *ptr, cudaTextureObject_t texObject, float x,
    float y)
{
	__nv_tex_surf_handler("__tex2D_v2", ptr, texObject, x, y);
}

template <class T>
static __device__ T tex2D(cudaTextureObject_t texObject, float x, float y)
{
	T ret;

	tex2D(&ret, texObject, x, y);
	return ret;
}

template <class T>
static __device__ void tex3D(T *ptr, cudaTextureObject_t texObject, float x,
    float y, float z)
{
	__nv_tex_surf_handler("__tex3D_v2", ptr, texObject, x, y, z);
}

template <class T>
static __device__ T tex3D(cudaTextureObject_t texObject, float x, float y,
    float z)
{
	T ret;

	tex3D(&ret, texObject, x, y, z);
	return ret;
}

#endif /* __cplusplus && __CUDA__ && __nv_tex_surf_handler */

#endif /* CUDA_NATIVE_TEXTURE_INDIRECT_FUNCTIONS_H_ */
