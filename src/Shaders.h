#pragma once
#include <string>

#include <MetalBackend.h>

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <SFML/Graphics.hpp>
#include <SFML/OpenGL.hpp>
#include <fstream>
#include <regex>
#include <Camera.h>
#include <filesystem>
#include <map>
#include <algorithm>
#include <sstream>
#include <Res.h>

namespace fs = std::filesystem;

#ifdef _WIN32
#include <Windows.h>
#define ERROR_MSG(x) MessageBox(nullptr, TEXT(x), TEXT("ERROR"), MB_OK);
#else
#include<iostream>
#define ERROR_MSG(x) std::cerr << x << std::endl;
#endif

bool INIT();

// Compute shader compiled at runtime: GLSL (as written for the original OpenGL
// renderer) -> SPIR-V (glslang) -> Metal Shading Language (SPIRV-Cross) -> Metal.
// Loose GLSL uniforms land in one uniform block whose CPU copy lives here.
class ComputeShader
{
public:
	struct UniformField
	{
		size_t offset;
		int type;   // spirv_cross::SPIRType::BaseType
		int vecsize, columns, matrix_stride;
	};

	gpu::Kernel *kernel = nullptr;
	std::vector<uint8_t> uniform_data;
	std::map<std::string, UniformField> uniform_fields;
	int local_size[3] = { 1, 1, 1 };

	ComputeShader();
	ComputeShader(const std::string file_path);

	void LoadShader(const std::string file_path);

	void Run(vec2 global);

	void setUniform(std::string name, float X, float Y);
	void setUniform(std::string name, float X, float Y, float Z);
	void setUniform(std::string name, float X);
	void setUniform(std::string name, int X);
	void setUniform(std::string name, glm::mat3 X, bool transpose);
	void setUniform(std::string name, glm::vec3 X);
	void setUniform(std::string name, glm::vec2 X);
	void setCamera(gl_camera cam);

	std::string PreprocessIncludes(const fs::path & filename, int level = 0);

	void SaveErrors(const fs::path & filename, std::string code, std::string errors);

	std::string LoadFileText(fs::path path);

	void Delete();

private:
	void WriteValues(const std::string &name, const double *v, int n);
};
