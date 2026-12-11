#include "Renderer.h"


Renderer::Renderer(int w, int h, std::string config_file)
{
	LoadConfigs(config_file);
	Initialize(w, h, config_file);
}

Renderer::Renderer(std::string config_file)
{
	LoadConfigs(config_file);
}

Renderer::Renderer()
{

}

void Renderer::LoadConfigs(std::string config_file)
{
	std::vector<fs::path> configs = GetFilesInFolder(fs::path(config_file).parent_path().string(), ".cfg");
	sort(configs.begin(), configs.end());
	for (auto &file : configs)
	{
		rendering_configurations.push_back(file.filename().string());
	}
	config_folder = fs::path(config_file).parent_path().string();
}

void Renderer::ClearTextures()
{
	for (auto t : main_textures) gpu::DeleteTexture(t);
	for (auto &stage : shader_textures)
		for (auto t : stage) gpu::DeleteTexture(t);
	gpu::DeleteTexture(illumination_texture);
	illumination_texture = -1;

	main_textures.clear();
	shader_textures.clear();
	global_size.clear();
}

void Renderer::ClearShaders()
{
	for (int i = 0; i < shader_pipeline.size(); i++)
	{
		shader_pipeline[i].Delete();
	}
	shader_pipeline.clear();
}


void Renderer::Initialize(int w, int h, std::string config_f)
{
	if (config_f == "")
	{
		config_f = config_file;
	}

	ClearShaders();
	weight_shader.Delete();
	ClearTextures();

	width = w;
	height = h;
	config_file = config_f;
	ParseConfig(true);

	std::string compute_folder = fs::path(config_file).parent_path().generic_string();
	weight_shader = ComputeShader(compute_folder + "/auto_exposure/auto_exposure_weighting.glsl");
}

void Renderer::ReInitialize(int w, int h)
{
	ClearTextures();

	width = w;
	height = h;
	ParseConfig(false);
}

// Reads the pipeline .cfg: creates the textures for every stage and, when
// load_shaders is set, compiles the stage shaders.
void Renderer::ParseConfig(bool load_shaders)
{
	variables["width"] = width;
	variables["height"] = height;
	camera.SetResolution(vec2(width, height));
	camera.SetAspectRatio((float)width / (float)height);

	ExprParser parser;
	std::string compute_folder = fs::path(config_file).parent_path().generic_string();

	std::ifstream config(config_file);
	if (config.fail())
	{
		ERROR_MSG("Error opening pipeline configuration");
		return;
	}
	std::string line;

	int element = -1;

	std::vector<gpu::Tex> stage_textures;
	vec2 global, tex_resolution;
	while (std::getline(config, line))
	{
		if (line.substr(0, 1) != "#")
		{
			parser.Parse(line);
			switch (element++)
			{
			case -1:
				for (int i = 0; i < parser.Evaluate(variables); i++)
				{
					main_textures.push_back(GenerateTexture(width, height));
				}
				break;
			case 0:
				if (load_shaders) LoadShader(compute_folder + "/" + line);
				break;
			case 1:
				global.x = ceil(parser.Evaluate(variables));
				break;
			case 2:
				global.y = ceil(parser.Evaluate(variables));
				break;
			case 3:
				tex_resolution.x = ceil(parser.Evaluate(variables));
				break;
			case 4:
				tex_resolution.y = ceil(parser.Evaluate(variables));
				break;
			case 5:
				for (int i = 0; i < parser.Evaluate(variables); i++)
				{
					stage_textures.push_back(GenerateTexture(tex_resolution.x, tex_resolution.y));
				}
				shader_textures.push_back(stage_textures);
				stage_textures.clear();
				global_size.push_back(global);
				element = 0;
				break;
			}
		}
	}
	config.close();

	// the last stage writes the displayed image: 8-bit, like the sf::Texture the
	// GL renderer wrote into. Mipmapped so its average can drive auto exposure.
	if (!shader_textures.empty())
	{
		for (auto &t : shader_textures.back())
		{
			int tw, th;
			gpu::TextureSize(t, tw, th);
			gpu::DeleteTexture(t);
			t = GenerateTexture(tw, th, gpu::RGBA8, true);
		}
	}

	illumination_texture = GenerateTexture(width, height, gpu::RGBA32F, true);
}


void Renderer::SetOutputTexture(sf::Texture & tex)
{
	output_texture = &tex;
}

void Renderer::LoadShader(std::string shader_file)
{
	shader_pipeline.push_back(ComputeShader(shader_file));
}

std::vector<std::string> Renderer::GetConfigurationsList()
{
	return rendering_configurations;
}

std::string Renderer::GetConfigFolder()
{
	return config_folder;
}

void Renderer::LoadExternalTextures(std::string texture_folder)
{
	std::vector<fs::path> images = GetFilesInFolder(texture_folder, ".png");
	for (auto &path : images)
	{
		sf::Image img;
		img.loadFromFile(path.string());
		input_textures.push_back(gpu::CreateTextureRGBA8(img.getSize().x, img.getSize().y, img.getPixelsPtr()));
	}
}

void Renderer::Render()
{
	int stages = global_size.size();
	for (int i = 0; i < stages; i++)
	{
		int tex_id = 0;

		//bind textures from the previous step
		if (i != 0)
		{
			for (int j = 0; j < shader_textures[i - 1].size(); j++)
			{
				gpu::BindImage(tex_id++, shader_textures[i - 1][j]);
			}
		}

		//bind textures from the current step
		for (int j = 0; j < shader_textures[i].size(); j++)
		{
			gpu::BindImage(tex_id++, shader_textures[i][j]);
		}

		//global textures
		for (int j = 0; j < main_textures.size(); j++)
		{
			gpu::BindImage(tex_id++, main_textures[j]);
		}

		//input textures
		for (auto extr_text : input_textures)
		{
			gpu::BindImage(tex_id++, extr_text);
		}

		gpu::BindImage(tex_id++, illumination_texture);
		
		shader_pipeline[i].setCamera(camera.GetGLdata());
		shader_pipeline[i].Run(global_size[i]);
	}

	camera.UpdateExposure(EvaluateAvgIllumination());

	//copy the final image into the SFML texture that gets drawn
	if (output_texture && stages > 0)
	{
		gpu::Tex final_tex = shader_textures[stages - 1][0];
		int w, h;
		gpu::TextureSize(final_tex, w, h);
		sf::Vector2u size = output_texture->getSize();
		if (size.x == (unsigned)w && size.y == (unsigned)h)
		{
			output_pixels.resize(size_t(w) * h * 4);
			gpu::ReadTexture(final_tex, 0, output_pixels.data(), output_pixels.size());
			output_texture->update(output_pixels.data());
		}
	}

	//increment frame number
	camera.Fpp();
}

float Renderer::EvaluateAvgIllumination()
{
	if (global_size.empty()) return 1.f;
	gpu::Tex final_tex = shader_textures[global_size.size() - 1][0];

	//if coordinate/depth map available 
	if (main_textures.size() > 0)
	{
		//precalculation
		gpu::BindImage(0, final_tex);
		gpu::BindImage(1, main_textures[0]); //depth
		gpu::BindImage(2, illumination_texture);
		weight_shader.setCamera(camera.GetGLdata());
		weight_shader.Run(vec2(ceil(width / 8.f), ceil(height / 8.f)));
	}

	gpu::Tex avg_tex = (main_textures.size() > 0) ? illumination_texture : final_tex;

	//get the average of the texture using mipmaps
	float avg[4] = { 0, 0, 0, 0 };
	int mipmap_level = floor(log2(float(std::max(width, height))));
	gpu::GenerateMipmaps(avg_tex);
	if (main_textures.size() > 0)
	{
		gpu::ReadTexture(avg_tex, mipmap_level, avg, sizeof(avg));
		return avg[0] / avg[1];
	}
	else
	{
		uint8_t px[4] = { 0, 0, 0, 0 };
		gpu::ReadTexture(avg_tex, mipmap_level, px, sizeof(px));
		for (int i = 0; i < 3; i++) avg[i] = px[i] / 255.f;
		return sqrt(avg[0] * avg[0] + avg[1] * avg[1] + avg[2] * avg[2]);
	}
}

gpu::Tex Renderer::GenerateTexture(float w, float h, gpu::Format format, bool mipmapped)
{
	return gpu::CreateTexture((int)w, (int)h, format, mipmapped);
}
