// Records the game simulation for the Rust rewrite's parity test: plays every level
// with a fixed scripted input for a fixed number of ticks and writes the scene state
// after every tick. Run from the build folder:
//   ./physics_trace <out_dir>   -> <out_dir>/physics_<level_id>.txt
// Build with -ffp-contract=off (see CMakeLists.txt) so the arithmetic is plain IEEE
// operations, as in the original MSVC build and in Rust.
#define private public // ponytail: test tool reads Scene internals; no accessors added for it
#define protected public
#include <Gamemodes.h>
#undef private
#undef protected
#include <Res.h>
#include <cmath>
#include <cstdio>
#include <iostream>

static const int kTicks = 1500;

// The same script is in the Rust test (src/scene.rs, scripted_input).
static void ScriptedInput(int t, float &fx, float &fy, float &cx, float &cy, float &cz)
{
	fx = 1.2f * std::sin(t * 0.017f); // magnitude above 1 exercises the normalization
	fy = std::cos(t * 0.011f);
	cx = 0.02f * std::sin(t * 0.005f);
	cy = 0.01f * std::cos(t * 0.013f);
	cz = (t % 200 < 5) ? 1.0f : ((t % 200 >= 100 && t % 200 < 105) ? -1.0f : 0.0f);
}

int main(int argc, char *argv[])
{
	if (argc < 2) { std::cerr << "usage: physics_trace <out_dir>" << std::endl; return 1; }
	sf::Music music[4];
	Scene scene(music);
	scene.levels.LoadLevelsFromFolder(level_folder);

	for (int id : scene.levels.getLevelIds())
	{
		std::string path = std::string(argv[1]) + "/physics_" + std::to_string(id) + ".txt";
		FILE *f = fopen(path.c_str(), "w");
		scene.StartSingle(id);
		for (int t = 0; t < kTicks; t++)
		{
			recording = false; // never write replay files from the test
			float fx, fy, cx, cy, cz;
			ScriptedInput(t, fx, fy, cx, cy, cz);
			// same order as the main loop: marble, then camera
			scene.UpdateMarble(fx, fy);
			scene.UpdateCamera(cx, cy, cz, false);

			const auto &m = scene.cam_mat;
			fprintf(f, "%d %d %d %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
				(int)scene.cam_mode, scene.timer, scene.sum_time,
				scene.marble_pos.x(), scene.marble_pos.y(), scene.marble_pos.z(),
				scene.marble_vel.x(), scene.marble_vel.y(), scene.marble_vel.z(),
				scene.marble_rad,
				m(0, 0), m(1, 0), m(2, 0), m(0, 1), m(1, 1), m(2, 1), m(0, 2), m(1, 2), m(2, 2),
				m(0, 3), m(1, 3), m(2, 3),
				scene.frac_params_smooth[0], scene.frac_params_smooth[1], scene.frac_params_smooth[2],
				scene.frac_params_smooth[4], scene.cam_dist_smooth);
		}
		fclose(f);
		std::cout << "level " << id << " (" << scene.level_copy.txt << "): final mode " << scene.cam_mode << std::endl;
	}
	return 0;
}
