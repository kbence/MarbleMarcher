#pragma once
// Minimal GPU compute backend used by Renderer/ComputeShader on macOS.
// Mirrors the handful of OpenGL calls the original renderer used:
// textures, image bindings (glBindImageTexture), compute dispatch,
// mipmap generation and texture readback. Implemented on Metal in MetalBackend.mm.
#include <string>
#include <cstddef>
#include <cstdint>

namespace gpu
{
	typedef int Tex; // index into the backend's texture table, -1 = none

	enum Format { RGBA32F, RGBA8 };

	struct Kernel; // opaque compiled compute pipeline

	bool Init();

	Tex CreateTexture(int w, int h, Format format, bool mipmapped);
	Tex CreateTextureRGBA8(int w, int h, const uint8_t *pixels);
	void DeleteTexture(Tex t);
	void TextureSize(Tex t, int &w, int &h);

	// like glBindImageTexture: slot == the GLSL binding index
	void BindImage(int slot, Tex t);

	Kernel *CreateKernel(const std::string &msl_source, const std::string &entry, std::string &error);
	void DeleteKernel(Kernel *k);

	// Encodes a dispatch using the currently bound image slots.
	// groups = number of threadgroups (glDispatchCompute args), local = threadgroup size.
	void Dispatch(Kernel *k, const void *uniforms, size_t uniform_size,
	              int gx, int gy, int lx, int ly, int lz);

	void GenerateMipmaps(Tex t);

	// Submits all queued work, waits for it, and copies mip `level` of t into dst
	// (tightly packed rows). Returns false if t is invalid.
	bool ReadTexture(Tex t, int level, void *dst, size_t dst_size);
}
