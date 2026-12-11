// Headless check for the Metal renderer: loads level 0 and renders it through the
// game's own init (InitializeRendering) for each pipeline config, saving PNGs.
// Run from the build folder: ./render_check  -> render_check_<config>.png
// Fails (exit 1) if a frame comes out flat or blown out, which is what a broken
// shader/binding/uniform path produces.
#include <Gamemodes.h>
#include <Res.h>
#include <iostream>
#include <fstream>
#include <cstdlib>
#include <spirv_cross/spirv_common.hpp>

// RENDER_TRACE=<dir>: also write <dir>/trace_<cfg>.txt with every uniform value
// of every rendered frame, so another renderer can replay exactly these frames.
static void DumpUniforms(std::ostream &out, const std::vector<ComputeShader> &pipeline)
{
	std::map<std::string, std::string> lines; // union over the stages, sorted
	for (const ComputeShader &sh : pipeline)
		for (auto &[name, f] : sh.uniform_fields)
		{
			std::string line;
			for (int c = 0; c < std::max(f.columns, 1); c++)
				for (int i = 0; i < f.vecsize; i++)
				{
					uint32_t bits;
					memcpy(&bits, sh.uniform_data.data() + f.offset + c * f.matrix_stride + 4 * i, 4);
					float fv; memcpy(&fv, &bits, 4);
					char buf[32];
					if (f.type == spirv_cross::SPIRType::Float) snprintf(buf, sizeof buf, " %.9g", fv);
					else if (f.type == spirv_cross::SPIRType::Int) snprintf(buf, sizeof buf, " %d", (int32_t)bits);
					else snprintf(buf, sizeof buf, " %u", bits);
					line += buf;
				}
			lines[name] = line;
		}
	for (auto &[name, v] : lines) out << name << v << "\n";
}

void InitializeRendering(std::string config); // Gamemodes.cpp

int main()
{
	sf::Context gl_context; // sf::Texture needs a GL context; rendering itself is Metal
	if (!INIT()) return 1;

	sf::Music music[4];
	Scene scene(music);
	scene.levels.LoadLevelsFromFolder(level_folder);
	Renderer rend(main_config);
	sf::Texture main_txt, screenshot_txt;
	SetPointers(nullptr, &scene, nullptr, &rend, &main_txt, &screenshot_txt);
	rend.LoadExternalTextures(textures_folder);

	const char *trace_dir = getenv("RENDER_TRACE");
	int failures = 0;
	for (std::string cfg : { "MAIN.cfg", "mainGI.cfg", "ORIGINAL.cfg", "NEON.cfg" })
	{
		InitializeRendering(cfg); // default settings: 1280x720

		scene.StartSingle(0);
		// the level intro blends camera and fractal params in over a few hundred ticks
		for (int i = 0; i < 600; i++) scene.UpdateCamera();
		// then let auto exposure settle
		std::ofstream trace;
		if (trace_dir)
		{
			trace.open(std::string(trace_dir) + "/trace_" + cfg.substr(0, cfg.size() - 4) + ".txt");
			trace << "resolution " << rend.camera.GetGLdata().resolution.x << " " << rend.camera.GetGLdata().resolution.y << "\n";
			for (auto &[k, v] : rend.variables) trace << "var " << k << " " << v << "\n";
			trace << "auto_exposure " << rend.camera.auto_exposure_speed << " " << rend.camera.auto_exposure_target
			      << " " << rend.camera.auto_exposure_range << "\n";
		}
		sf::Clock clock;
		for (int i = 0; i < 60; i++)
		{
			scene.UpdateCamera();
			scene.WriteRenderer(rend);
			rend.Render();
			if (trace_dir)
			{
				trace << "frame " << i << "\n";
				DumpUniforms(trace, rend.shader_pipeline);
			}
		}

		float ms = clock.getElapsedTime().asMilliseconds() / 60.f;
		sf::Image img = main_txt.copyToImage();
		const sf::Uint8 *px = img.getPixelsPtr();
		size_t n = size_t(img.getSize().x) * img.getSize().y;
		size_t distinct = 0, white = 0;
		for (size_t i = 1; i < n; i++) distinct += memcmp(px + 4 * i, px, 3) != 0;
		for (size_t i = 0; i < n; i++) white += px[4 * i] > 250 && px[4 * i + 1] > 250 && px[4 * i + 2] > 250;
		bool bad = distinct < n / 10 || white > n / 2;
		std::string file = "render_check_" + cfg.substr(0, cfg.size() - 4) + ".png";
		img.saveToFile(trace_dir ? std::string(trace_dir) + "/" + file : file);
		std::cout << (bad ? "BAD  " : "ok   ") << file << "  (" << 100 * white / n << "% white, " << ms << " ms/frame)" << std::endl;
		failures += bad;
	}
	return failures ? 1 : 0;
}
