// GD Bot : le "bras" du bot. Il exécute les clics envoyés par gdbot.py et renvoie le résultat.
#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace geode::prelude;
namespace fs = std::filesystem;

namespace bot {
    struct Input { unsigned tick; bool down; };
    bool session = false;    // le script a la main sur le jeu
    bool active = false;     // un essai est en cours
    bool injecting = false;  // clic ou reset venant du bot
    bool show = false;       // replay visible à vitesse normale
    int job = 0, speed = 1, idle = 0;
    float acc = 0.f;
    std::vector<Input> inputs;
    size_t next = 0;

    fs::path const& dir() {
        static fs::path const p = [] {
            fs::path d(Mod::get()->getSaveDir().native());
            std::error_code ec;
            fs::create_directories(d, ec);
            return d;
        }();
        return p;
    }

    void report(char const* status, PlayLayer* pl) {
        active = false;
        idle = 0;
        auto tmp = dir() / "result.tmp";
        {
            std::ofstream out(tmp);
            out << job << ' ' << status << ' ' << pl->m_gameState.m_currentProgress << ' '
                << pl->getCurrentPercent() << ' '
                << (pl->m_player1 ? pl->m_player1->getPositionY() : 0.f) << '\n';
        }
        std::error_code ec;
        fs::rename(tmp, dir() / "result.txt", ec);
    }

    void release(PlayLayer* pl) {
        injecting = true;
        pl->handleButton(false, 1, true);
        injecting = false;
    }

    void restart(PlayLayer* pl) {
        release(pl);
        injecting = true;
        pl->resetLevel();
        injecting = false;
    }

    // Lit command.txt : "id vitesse montrer n" puis n lignes "tick 0|1"
    void poll(PlayLayer* pl) {
        auto path = dir() / "command.txt";
        std::error_code ec;
        if (!fs::exists(path, ec)) return;
        int id = 0, spd = 0, sh = 0;
        size_t n = 0;
        std::vector<Input> in;
        {
            std::ifstream f(path);
            if (!(f >> id >> spd >> sh >> n)) return;
            for (size_t i = 0; i < n; ++i) {
                unsigned tick = 0;
                int down = 0;
                if (!(f >> tick >> down)) return;
                in.push_back({tick, down != 0});
            }
        }
        fs::remove(path, ec);
        job = id;

        if (spd <= 0) {  // ordre d'arrêt
            if (session) restart(pl);
            session = false;
            return;
        }
        if (pl->m_isPlatformer) {
            report("platformer", pl);
            session = false;
            return;
        }
        inputs = std::move(in);
        speed = spd;
        show = sh != 0;
        session = true;
        pl->m_isTestMode = true;  // mode sûr : aucune progression enregistrée
        if (pl->m_isPracticeMode) pl->togglePracticeMode(false);
        restart(pl);
        next = 0;
        acc = 0.f;
        active = true;
    }

    bool isCurrent(GJBaseGameLayer* layer) {
        auto pl = PlayLayer::get();
        return pl && static_cast<GJBaseGameLayer*>(pl) == layer;
    }
}

class $modify(BotGameLayer, GJBaseGameLayer) {
    void update(float dt) {
        if (!bot::isCurrent(this)) return GJBaseGameLayer::update(dt);
        auto pl = PlayLayer::get();
        if (!bot::active) bot::poll(pl);
        if (!bot::session) return GJBaseGameLayer::update(dt);
        if (!bot::active) {
            // jeu figé en attendant le script ; on abandonne après environ 10 s
            if (++bot::idle > 600) bot::session = false;
            return;
        }
        int steps = bot::speed;
        if (bot::show) {
            bot::acc += dt;
            steps = static_cast<int>(bot::acc * 60.f);
            bot::acc -= steps / 60.f;
        }
        // pas de temps fixe : chaque essai est identique, quel que soit le FPS
        for (int i = 0; i < steps && bot::active; ++i) {
            GJBaseGameLayer::update(1.f / 60.f);
            if (bot::active && m_gameState.m_currentProgress > 240u * 900u)
                bot::report("timeout", pl);
        }
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        if (bot::active && bot::isCurrent(this)) {
            unsigned tick = m_gameState.m_currentProgress;
            while (bot::next < bot::inputs.size() && bot::inputs[bot::next].tick <= tick) {
                bot::injecting = true;
                this->handleButton(bot::inputs[bot::next].down, 1, true);
                bot::injecting = false;
                ++bot::next;
            }
        }
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
    }

    void handleButton(bool down, int button, bool isPlayer1) {
        // tes propres clics sont ignorés pendant que le bot joue
        if (bot::session && !bot::injecting && bot::isCurrent(this)) return;
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }
};

class $modify(BotPlayLayer, PlayLayer) {
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (!bot::session || object == m_anticheatSpike)
            return PlayLayer::destroyPlayer(player, object);
        // on n'appelle pas l'original : pas d'animation de mort, on enchaîne
        if (bot::active) bot::report("dead", this);
    }

    void levelComplete() {
        if (!bot::session) return PlayLayer::levelComplete();
        if (!bot::active) return;
        bool showing = bot::show;
        bot::report("complete", this);
        if (showing) {
            bot::session = false;
            m_isTestMode = true;
            PlayLayer::levelComplete();
        }
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        if (bot::active && !bot::injecting) bot::next = 0;
    }

    void pauseGame(bool unfocused) {
        // permet de faire Alt+Tab sans mettre le bot en pause
        if (unfocused && bot::session) return;
        PlayLayer::pauseGame(unfocused);
    }

    void onQuit() {
        if (bot::active) bot::report("quit", this);
        bot::session = false;
        PlayLayer::onQuit();
    }
};
