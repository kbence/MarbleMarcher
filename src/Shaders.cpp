#include "Shaders.h"
#include <glslang/Public/ShaderLang.h>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/SPIRV/GlslangToSpv.h>
#include <spirv_cross/spirv_msl.hpp>
#include <cstring>

bool initialized = false;

ComputeShader::ComputeShader()
{

}

ComputeShader::ComputeShader(const std::string file_path)
{
	LoadShader(file_path);
}

std::string ComputeShader::LoadFileText(fs::path path)
{
	std::string text;
	std::ifstream TextStream(path, std::ios::in);
	if (TextStream.is_open())
	{
		std::string Line = "";
		while (getline(TextStream, Line))
			text += Line + "\n";
		TextStream.close();
	}
	else
	{
		ERROR_MSG("Impossible to open text file");
	}
	return text;
}

void ComputeShader::Delete()
{
	gpu::DeleteKernel(kernel);
	kernel = nullptr;
}

static bool CompileToSpirv(const std::string &code, std::vector<uint32_t> &spirv, std::string &log)
{
	const char *src = code.c_str();
	glslang::TShader shader(EShLangCompute);
	shader.setStrings(&src, 1);
	shader.setEnvInput(glslang::EShSourceGlsl, EShLangCompute, glslang::EShClientVulkan, 100);
	shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
	shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
	// the shaders use loose (non-block) uniforms like OpenGL does; relaxed rules
	// gather them into one default uniform block
	shader.setEnvInputVulkanRulesRelaxed();
	shader.setAutoMapBindings(true);
	shader.setAutoMapLocations(true);

	EShMessages msgs = (EShMessages)(EShMsgSpvRules | EShMsgVulkanRules);
	if (!shader.parse(GetDefaultResources(), 100, false, msgs))
	{
		log = shader.getInfoLog();
		return false;
	}
	glslang::TProgram program;
	program.addShader(&shader);
	if (!program.link(msgs) || !program.mapIO())
	{
		log = program.getInfoLog();
		return false;
	}
	glslang::GlslangToSpv(*program.getIntermediate(EShLangCompute), spirv);
	return true;
}

// flatten the uniform block into "Camera.position"-style names, like glGetUniformLocation sees them
static void ReflectStruct(spirv_cross::CompilerMSL &msl, const spirv_cross::SPIRType &type, size_t base,
                          const std::string &prefix, std::map<std::string, ComputeShader::UniformField> &out)
{
	for (uint32_t i = 0; i < type.member_types.size(); i++)
	{
		const spirv_cross::SPIRType &mt = msl.get_type(type.member_types[i]);
		std::string name = prefix + msl.get_member_name(type.self, i);
		size_t offset = base + msl.type_struct_member_offset(type, i);
		if (mt.basetype == spirv_cross::SPIRType::Struct)
		{
			ReflectStruct(msl, mt, offset, name + ".", out);
			continue;
		}
		ComputeShader::UniformField f;
		f.offset = offset;
		f.type = mt.basetype;
		f.vecsize = mt.vecsize;
		f.columns = mt.columns;
		f.matrix_stride = mt.columns > 1 ? msl.type_struct_member_matrix_stride(type, i) : 0;
		out[name] = f;
	}
}

void ComputeShader::LoadShader(const std::string file_path)
{
	if (!initialized)
	{
		glslang::InitializeProcess();
		initialized = true;
	}

	std::string code = PreprocessIncludes(fs::path(file_path));

	std::vector<uint32_t> spirv;
	std::string log;
	if (!CompileToSpirv(code, spirv, log))
	{
		ERROR_MSG(("Compute shader compilation error. \n" + log).c_str());
		SaveErrors(file_path, code, log);
		return;
	}

	spirv_cross::CompilerMSL msl(std::move(spirv));
	spirv_cross::CompilerMSL::Options opts = msl.get_msl_options();
	opts.platform = spirv_cross::CompilerMSL::Options::macOS;
	opts.set_msl_version(3, 0);
	msl.set_msl_options(opts);

	// keep the GLSL binding numbers as Metal texture indices so the renderer can
	// bind by the same slot numbers it passed to glBindImageTexture
	spirv_cross::ShaderResources res = msl.get_shader_resources();
	for (auto &img : res.storage_images)
	{
		spirv_cross::MSLResourceBinding b;
		b.stage = spv::ExecutionModelGLCompute;
		b.desc_set = msl.get_decoration(img.id, spv::DecorationDescriptorSet);
		b.binding = msl.get_decoration(img.id, spv::DecorationBinding);
		b.msl_texture = b.binding;
		msl.add_msl_resource_binding(b);
	}
	uniform_fields.clear();
	uniform_data.clear();
	for (auto &ubo : res.uniform_buffers)
	{
		spirv_cross::MSLResourceBinding b;
		b.stage = spv::ExecutionModelGLCompute;
		b.desc_set = msl.get_decoration(ubo.id, spv::DecorationDescriptorSet);
		b.binding = msl.get_decoration(ubo.id, spv::DecorationBinding);
		b.msl_buffer = 0;
		msl.add_msl_resource_binding(b);

		const spirv_cross::SPIRType &type = msl.get_type(ubo.base_type_id);
		uniform_data.assign(msl.get_declared_struct_size(type), 0);
		ReflectStruct(msl, type, 0, "", uniform_fields);
	}
	if (res.uniform_buffers.size() > 1)
		ERROR_MSG(("Unexpected extra uniform blocks in " + file_path).c_str());

	for (int i = 0; i < 3; i++)
		local_size[i] = std::max(1u, msl.get_execution_mode_argument(spv::ExecutionModeLocalSize, i));

	std::string source;
	try
	{
		source = msl.compile();
	}
	catch (const std::exception &e)
	{
		ERROR_MSG(("SPIRV-Cross error in " + file_path + "\n" + e.what()).c_str());
		return;
	}

	std::string entry = msl.get_cleansed_entry_point_name("main", spv::ExecutionModelGLCompute);
	kernel = gpu::CreateKernel(source, entry, log);
	if (!kernel)
	{
		ERROR_MSG(("Metal compile error in " + file_path + "\n" + log).c_str());
		SaveErrors(file_path, source, log);
	}
}

void ComputeShader::Run(vec2 global)
{
	gpu::Dispatch(kernel, uniform_data.data(), uniform_data.size(),
		(int)ceil(global.x), (int)ceil(global.y), local_size[0], local_size[1], local_size[2]);
}

// Writes n values to a uniform, converting to the declared type like glUniform* does
// (e.g. glUniform1i on a bool). Unknown names are ignored, like location -1 in GL.
// double holds every float and int the game passes exactly.
void ComputeShader::WriteValues(const std::string &name, const double *v, int n)
{
	auto it = uniform_fields.find(name);
	if (it == uniform_fields.end()) return;
	const UniformField &f = it->second;
	uint8_t *dst = uniform_data.data() + f.offset;

	for (int c = 0; c < std::max(f.columns, 1); c++)
	{
		// matrices are column-major with matrix_stride between columns
		uint8_t *col = dst + c * f.matrix_stride;
		for (int i = 0; i < f.vecsize && c * f.vecsize + i < n; i++)
		{
			double x = v[c * f.vecsize + i];
			uint32_t bits;
			switch (f.type)
			{
			case spirv_cross::SPIRType::Float: { float y = (float)x; memcpy(&bits, &y, 4); break; }
			case spirv_cross::SPIRType::Int: { int32_t y = (int32_t)x; memcpy(&bits, &y, 4); break; }
			case spirv_cross::SPIRType::UInt:
			case spirv_cross::SPIRType::Boolean: bits = x > 0 ? (uint32_t)x : 0u; break;
			default: continue;
			}
			memcpy(col + 4 * i, &bits, 4);
		}
	}
}

template<int N> static void Widen(const float *src, double (&dst)[N])
{
	for (int i = 0; i < N; i++) dst[i] = src[i];
}

void ComputeShader::setUniform(std::string name, float X, float Y)
{
	double v[2] = { X, Y };
	WriteValues(name, v, 2);
}

void ComputeShader::setUniform(std::string name, float X, float Y, float Z)
{
	double v[3] = { X, Y, Z };
	WriteValues(name, v, 3);
}

void ComputeShader::setUniform(std::string name, float X)
{
	double v = X;
	WriteValues(name, &v, 1);
}

void ComputeShader::setUniform(std::string name, int X)
{
	double v = X;
	WriteValues(name, &v, 1);
}

void ComputeShader::setUniform(std::string name, glm::mat3 X, bool transpose)
{
	if (transpose) X = glm::transpose(X);
	double v[9];
	Widen(glm::value_ptr(X), v);
	WriteValues(name, v, 9);
}

void ComputeShader::setUniform(std::string name, glm::vec3 X)
{
	double v[3];
	Widen(glm::value_ptr(X), v);
	WriteValues(name, v, 3);
}

void ComputeShader::setUniform(std::string name, glm::vec2 X)
{
	double v[2];
	Widen(glm::value_ptr(X), v);
	WriteValues(name, v, 2);
}

void ComputeShader::setCamera(gl_camera cam)
{
	setUniform("Camera.position", cam.position);
	setUniform("Camera.bokeh", cam.bokeh);
	setUniform("Camera.dirx", cam.dirx);
	setUniform("Camera.diry", cam.diry);
	setUniform("Camera.dirz", cam.dirz);
	setUniform("Camera.aspect_ratio", cam.aspect_ratio);
	setUniform("Camera.exposure", cam.exposure);
	setUniform("Camera.focus", cam.focus);
	setUniform("Camera.FOV", cam.FOV);
	setUniform("Camera.mblur", cam.mblur);
	setUniform("Camera.position", cam.position);
	setUniform("Camera.resolution", cam.resolution);
	setUniform("Camera.size", cam.size);
	setUniform("Camera.bloomradius", cam.bloomradius);
	setUniform("Camera.bloomintensity", cam.bloomintensity);
	setUniform("Camera.speckle", cam.speckle);
	setUniform("Camera.cross_eye", cam.cross_eye);
	setUniform("Camera.eye_separation", cam.eye_separation);
	setUniform("iFrame", cam.iFrame);
}

bool INIT()
{
	if (!gpu::Init())
	{
		ERROR_MSG("Failed to initialize Metal\n");
		return false;
	}
	return true;
}


std::string ComputeShader::PreprocessIncludes(const fs::path& filename, int level /*= 0 */)
{
	if (level > 32)
		ERROR_MSG("Header inclusion depth limit reached, might be caused by cyclic header inclusion");
	using namespace std;

	//match regular expression
	static const regex re("^[ ]*#include\\s*[\"<](.*)[\">].*");
	stringstream input;
	stringstream output;
	input << LoadFileText(filename);

	smatch matches;
	string line;
	while (std::getline(input, line))
	{
		if (regex_search(line, matches, re))
		{
			//add the code from the included file
			std::string include_file = compute_folder + "/" + matches[1].str();
			output << PreprocessIncludes(include_file, level + 1) << endl;
		}
		else
		{
			output << line << "\n";
		}
	}
	return output.str();
}

void ComputeShader::SaveErrors(const fs::path& filename, std::string code, std::string errors)
{
	fs::path outf = (filename.parent_path() / filename.filename()).concat("_error.txt");
	std::ofstream error_out(outf);

	error_out << code << std::endl << errors;
	error_out.close();
}
