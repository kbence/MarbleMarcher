// Headless check for the Metal renderer: loads level 0 and renders it through the
// game's own init (InitializeRendering) for each pipeline config, saving PNGs.
// Run from the build folder: ./render_check  -> render_check_<config>.png
// Fails (exit 1) if a frame comes out flat or blown out, which is what a broken
// shader/binding/uniform path produces.
#include <Gamemodes.h>
#include <Res.h>
#include <iostream>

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

	int failures = 0;
	for (std::string cfg : { "MAIN.cfg", "mainGI.cfg", "ORIGINAL.cfg", "NEON.cfg" })
	{
		InitializeRendering(cfg); // default settings: 1280x720

		scene.StartSingle(0);
		// the level intro blends camera and fractal params in over a few hundred ticks
		for (int i = 0; i < 600; i++) scene.UpdateCamera();
		// then let auto exposure settle
		sf::Clock clock;
		for (int i = 0; i < 60; i++)
		{
			scene.UpdateCamera();
			scene.WriteRenderer(rend);
			rend.Render();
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
		img.saveToFile(file);
		std::cout << (bad ? "BAD  " : "ok   ") << file << "  (" << 100 * white / n << "% white, " << ms << " ms/frame)" << std::endl;
		failures += bad;
	}
	return failures ? 1 : 0;
}
