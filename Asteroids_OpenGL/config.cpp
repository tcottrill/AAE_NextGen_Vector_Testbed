#include "config.h"
#include "iniFile.h"

#include <cstring>
#include <string>
#include <utility>
#include <vector>

static const char* kSettingsIni = "assets\\game.ini";

// Until 2026-12 the MAME file code switched the open ini to aae.ini at the
// first ROM / config load and never switched back, so every setting saved
// from the menus and the CRT dialog after that went to aae.ini instead of
// game.ini. Once, move those over: the [crt] / [crt_<game>] sections and the
// [main] keys the program writes. aae.ini's values are the ones last chosen,
// so they win; game.ini then records that the move is done.
static void move_settings_from_aae_ini()
{
    if (get_config_int("main", "settings_from_aae_ini", 0) != 0) return;

    static const char* kMainKeys[] = { "game", "renderer", "hdr", "keep_aspect", "fullscreen",
        "render_res", "artwork", "overlay", "shots_textured" };
    std::vector<std::pair<std::string, std::pair<std::string, std::string>>> moved;   // section, key, value

    SetIniFile("aae.ini");
    for (const std::string& sec : get_config_sections()) {
        const bool crt = (sec == "crt" || sec.rfind("crt_", 0) == 0);
        if (!crt && sec != "main") continue;
        for (const auto& kv : get_config_section(sec)) {
            bool take = crt;
            for (const char* k : kMainKeys) if (!crt && kv.first == k) take = true;
            if (take) moved.push_back({ sec, kv });
        }
    }
    SetIniFile(kSettingsIni);

    for (const auto& m : moved)
        set_config_string(m.first.c_str(), m.second.first.c_str(), m.second.second.c_str());
    set_config_int("main", "settings_from_aae_ini", 1);
    LOG_INFO("Settings: moved %d values saved in aae.ini to game.ini", (int)moved.size());
}

//SETUP CONFIGURATION DATA
void setup_config(void)
{
    static int doneonce = 0;

    LOG_INFO("Starting");

    //LOG_INFO("Loading configuration information for %s",gamename[gamenum]);
    //LOG_INFO("Starting 2");
    if (doneonce == 0) SetIniFile(kSettingsIni);
    else return;
    doneonce = 1;
    move_settings_from_aae_ini();

    //////VIDEO///////////
    config.prescale = get_config_int("main", "prescale", 1);
    config.samplelevel = get_config_int("main", "samplelevel", -1);
    config.audio_samplerate = get_config_int("main", "samplerate", 44100);
    if (config.audio_samplerate < 8000) config.audio_samplerate = 44100;

    if (Machine) Machine->sample_rate = config.audio_samplerate;
    LOG_INFO("Audio samplerate %d", config.audio_samplerate);

    config.anisfilter = get_config_int("main", "anisfilter", 0);
    config.translucent = get_config_int("main", "translucent", 0);
    config.accumlevel = get_config_int("main", "accumlevel", 0);
    config.bezel = get_config_int("main", "bezel", 1);
    config.artwork = get_config_int("main", "artwork", 1);
    config.artcrop = get_config_int("main", "artcrop", 1);
    config.overlay = get_config_int("main", "overlay", 1);
    config.screenw = get_config_int("main", "screenw", 1024);
    config.screenh = get_config_int("main", "screenh", 768);
    config.windowed = get_config_int("main", "windowed", 1);
    config.vid_rotate = get_config_int("main", "vid_rotate", 1);
    config.colordepth = get_config_int("main", "colordepth", 32);
    config.linewidth = get_config_float("main", "linewidth", 1.5);
    config.pointsize = get_config_float("main", "pointsize", 1.0);
    config.forcesync = get_config_int("main", "force_vsync", 1);

    config.snappng = get_config_int("main", "snappng", 1);
    //config.shotsize = get_config_float("main", "shotsize" , 8);
    config.showfps = get_config_int("main", "showfps", 0);
    config.gamma_adj = get_config_int("main", "gamma-adj", 0);

    //////KEYS///////
    config.ksfps = get_config_int("main", "ksfps", 56);

    config.kquit = get_config_int("main", "kquit", 59);
    config.kmenu = get_config_int("main", "kmenu", 64);
    config.kreset = get_config_int("main", "kreset", 107);
    config.ktest = get_config_int("main", "ktest", 75);
    config.kpause = get_config_int("main", "kpause", 16);
    config.ksnap = get_config_int("main", "ksnap", 59);

    ////MOUSE//////////////////
    config.mouse1xs = get_config_int("main", "mouse1xs", 5);
    config.mouse1ys = get_config_int("main", "mouse1xy", 5);
    config.mouse1x_invert = get_config_int("main", "mouse1x_invert", 0);
    config.mouse1y_invert = get_config_int("main", "mouse1y_invert", 0);
    config.mouse1b1 = get_config_int("main", "mouse1b1", 41);
    config.mouse1b2 = get_config_int("main", "mouse1b2", 42);

    ///////GAME SPECIFIC///////////////
    config.bonuslevel = get_config_int("main", "bonuslevel", 0);
    config.difficulty = get_config_int("main", "difficulty", 3);
    config.freeplay = get_config_int("main", "freeplay", 0);
    config.lives = get_config_int("main", "lives", 3);
    config.language = get_config_int("main", "language", 0);
    config.cocktail = get_config_int("main", "cocktail", 0);
    config.plays = get_config_int("main", "plays", 0);

    config.psnoise = get_config_int("main", "psnoise", 10);
    config.hvnoise = get_config_int("main", "hvnoise", 10);
    config.pshiss = get_config_int("main", "pshiss", 10);
    config.pokeyvol = get_config_int("main", "pokeyvol", 200);
    config.mainvol = get_config_int("main", "mainvol", 200);
    config.noisevol = get_config_int("main", "noisevol", 30);
    config.priority = get_config_int("main", "priority", 1);
    config.showinfo = get_config_int("main", "showinfo", 1);

    //Now for the game specific config overrides.
    LOG_INFO("CONFIG_END");
}

void setup_game_config(void)
{
    char fullpath[255];

    //setup_config(); //SET INITIAL VALUES ALL OVER AGAIN

    LOG_INFO("Running game specific config");
    //strcpy (fullpath,"cfg");
    //strcat (fullpath, "\\");
    //strcat (fullpath,gamename[gamenum]);
    //strcat (fullpath, ".ini");

    //strcpy (fullpath,gamename[gamenum]);
    //strcat (fullpath, ".ini");
    //override_config_file(fullpath);

    LOG_INFO("overide config path %s", fullpath);

    /*
	...  I removed this for now. .. for this test code I am not maintaining per-game configs
    */
}
