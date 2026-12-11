// Metal implementation of MetalBackend.h. Compiled with -fobjc-arc.
#import <Metal/Metal.h>
#include "MetalBackend.h"
#include <vector>
#include <iostream>
#include <algorithm>
#include <cstring>

namespace
{
	const int kMaxSlots = 31;

	id<MTLDevice> device;
	id<MTLCommandQueue> queue;
	id<MTLCommandBuffer> cmd;           // work recorded since the last flush
	id<MTLComputeCommandEncoder> compute;

	std::vector<id<MTLTexture>> textures; // index == gpu::Tex
	std::vector<gpu::Tex> free_ids;
	gpu::Tex slots[kMaxSlots];

	id<MTLCommandBuffer> CommandBuffer()
	{
		if (!cmd) cmd = [queue commandBuffer];
		return cmd;
	}

	void EndCompute()
	{
		if (compute) { [compute endEncoding]; compute = nil; }
	}

	id<MTLComputeCommandEncoder> Compute()
	{
		// one serial encoder: each dispatch sees the writes of the previous one,
		// which is what glMemoryBarrier gave the original pipeline
		if (!compute) compute = [CommandBuffer() computeCommandEncoder];
		return compute;
	}

	void Flush()
	{
		EndCompute();
		if (cmd)
		{
			[cmd commit];
			[cmd waitUntilCompleted];
			if (cmd.error) std::cerr << "Metal command buffer error: " << cmd.error.localizedDescription.UTF8String << std::endl;
			cmd = nil;
		}
	}

	gpu::Tex Store(id<MTLTexture> t)
	{
		if (!t) return -1;
		if (!free_ids.empty())
		{
			gpu::Tex id = free_ids.back();
			free_ids.pop_back();
			textures[id] = t;
			return id;
		}
		textures.push_back(t);
		return (gpu::Tex)textures.size() - 1;
	}

	id<MTLTexture> Get(gpu::Tex t)
	{
		return (t >= 0 && t < (int)textures.size()) ? textures[t] : nil;
	}
}

struct gpu::Kernel
{
	id<MTLComputePipelineState> pipeline;
};

bool gpu::Init()
{
	if (device) return true;
	device = MTLCreateSystemDefaultDevice();
	if (!device)
	{
		std::cerr << "No Metal device found" << std::endl;
		return false;
	}
	queue = [device newCommandQueue];
	std::fill(slots, slots + kMaxSlots, -1);
	return true;
}

gpu::Tex gpu::CreateTexture(int w, int h, Format format, bool mipmapped)
{
	MTLTextureDescriptor *d = [MTLTextureDescriptor
		texture2DDescriptorWithPixelFormat:(format == RGBA8 ? MTLPixelFormatRGBA8Unorm : MTLPixelFormatRGBA32Float)
		width:std::max(w, 1) height:std::max(h, 1) mipmapped:mipmapped];
	d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
	d.storageMode = MTLStorageModePrivate;
	return Store([device newTextureWithDescriptor:d]);
}

gpu::Tex gpu::CreateTextureRGBA8(int w, int h, const uint8_t *pixels)
{
	MTLTextureDescriptor *d = [MTLTextureDescriptor
		texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:NO];
	d.usage = MTLTextureUsageShaderRead;
	d.storageMode = MTLStorageModeShared;
	id<MTLTexture> t = [device newTextureWithDescriptor:d];
	[t replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:pixels bytesPerRow:w * 4];
	return Store(t);
}

void gpu::DeleteTexture(Tex t)
{
	if (!Get(t)) return;
	// queued work may still reference it; Metal retains resources used by a
	// command buffer, so dropping our reference is safe
	textures[t] = nil;
	free_ids.push_back(t);
	for (Tex &s : slots) if (s == t) s = -1;
}

void gpu::TextureSize(Tex t, int &w, int &h)
{
	id<MTLTexture> tex = Get(t);
	w = tex ? (int)tex.width : 0;
	h = tex ? (int)tex.height : 0;
}

void gpu::BindImage(int slot, Tex t)
{
	if (slot >= 0 && slot < kMaxSlots) slots[slot] = t;
}

gpu::Kernel *gpu::CreateKernel(const std::string &msl_source, const std::string &entry, std::string &error)
{
	NSError *err = nil;
	MTLCompileOptions *opts = [MTLCompileOptions new];
	opts.languageVersion = MTLLanguageVersion3_0;
	id<MTLLibrary> lib = [device newLibraryWithSource:[NSString stringWithUTF8String:msl_source.c_str()]
	                                          options:opts error:&err];
	if (!lib)
	{
		error = err ? err.localizedDescription.UTF8String : "unknown Metal compile error";
		return nullptr;
	}
	id<MTLFunction> fn = [lib newFunctionWithName:[NSString stringWithUTF8String:entry.c_str()]];
	if (!fn)
	{
		error = "entry point " + entry + " not found";
		return nullptr;
	}
	id<MTLComputePipelineState> ps = [device newComputePipelineStateWithFunction:fn error:&err];
	if (!ps)
	{
		error = err ? err.localizedDescription.UTF8String : "pipeline creation failed";
		return nullptr;
	}
	Kernel *k = new Kernel;
	k->pipeline = ps;
	return k;
}

void gpu::DeleteKernel(Kernel *k)
{
	delete k;
}

void gpu::Dispatch(Kernel *k, const void *uniforms, size_t uniform_size,
                   int gx, int gy, int lx, int ly, int lz)
{
	if (!k || gx <= 0 || gy <= 0) return;
	id<MTLComputeCommandEncoder> enc = Compute();
	[enc setComputePipelineState:k->pipeline];
	for (int i = 0; i < kMaxSlots; i++)
		if (id<MTLTexture> t = Get(slots[i])) [enc setTexture:t atIndex:i];
	if (uniform_size > 0) [enc setBytes:uniforms length:uniform_size atIndex:0];
	[enc dispatchThreadgroups:MTLSizeMake(gx, gy, 1) threadsPerThreadgroup:MTLSizeMake(lx, ly, lz)];
}

void gpu::GenerateMipmaps(Tex t)
{
	id<MTLTexture> tex = Get(t);
	if (!tex || tex.mipmapLevelCount < 2) return;
	EndCompute();
	id<MTLBlitCommandEncoder> blit = [CommandBuffer() blitCommandEncoder];
	[blit generateMipmapsForTexture:tex];
	[blit endEncoding];
}

bool gpu::ReadTexture(Tex t, int level, void *dst, size_t dst_size)
{
	id<MTLTexture> tex = Get(t);
	if (!tex) return false;
	level = std::min(level, (int)tex.mipmapLevelCount - 1);
	NSUInteger w = std::max<NSUInteger>(tex.width >> level, 1);
	NSUInteger h = std::max<NSUInteger>(tex.height >> level, 1);
	NSUInteger bpp = tex.pixelFormat == MTLPixelFormatRGBA8Unorm ? 4 : 16;
	NSUInteger size = w * h * bpp;

	// ponytail: allocates a staging buffer per read (~8MB at 1080p for the frame);
	// keep a persistent one if this shows up in a profile
	id<MTLBuffer> staging = [device newBufferWithLength:size options:MTLResourceStorageModeShared];
	EndCompute();
	id<MTLBlitCommandEncoder> blit = [CommandBuffer() blitCommandEncoder];
	[blit copyFromTexture:tex sourceSlice:0 sourceLevel:level sourceOrigin:MTLOriginMake(0, 0, 0)
	           sourceSize:MTLSizeMake(w, h, 1) toBuffer:staging destinationOffset:0
	  destinationBytesPerRow:w * bpp destinationBytesPerImage:size];
	[blit endEncoding];
	Flush();
	memcpy(dst, staging.contents, std::min<size_t>(size, dst_size));
	return true;
}
