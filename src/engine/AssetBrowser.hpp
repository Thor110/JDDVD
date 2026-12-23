#pragma once
// In-engine browser for the resources in the user's game data: textures,
// sounds, meshes and level structure (EMOD). It exercises the resource index, DDS decoding, audio
// output and mesh decoding against the real data.

#include "formats/asura/Animation.hpp"
#include <map>
#include <random>
#include <utility>
#include "formats/asura/Chunks.hpp"
#include "formats/asura/Collision.hpp"
#include "formats/asura/Skeleton.hpp"
#include "formats/asura/LevelMesh.hpp"
#include "formats/asura/Mesh.hpp"
#include "formats/asura/ResourceIndex.hpp"
#include "formats/asura/Sound.hpp"
#include "formats/asura/Entity.hpp"
#include "formats/asura/Cutscene.hpp"
#include "formats/asura/CharacterAi.hpp"
#include "game/CutscenePlayer.hpp"
#include "game/ModelLighting.hpp"
#include "game/Ambience.hpp"
#include "game/LevelVisibility.hpp"
#include "game/Lift.hpp"
#include "formats/asura/Navigation.hpp"
#include "game/Particles.hpp"
#include "formats/asura/SoundBank.hpp"
#include "formats/asura/Tannoy.hpp"
#include "engine/AudioMixer.hpp"
#include "engine/GameHud.hpp"
#include "engine/MusicPlayer.hpp"
#include "game/Character.hpp"
#include "game/Actors.hpp"
#include "game/ActorClips.hpp"
#include "game/ViewArms.hpp"
#include "game/Objectives.hpp"
#include "formats/asura/Objectives.hpp"
#include "game/FixedStep.hpp"
#include "game/Script.hpp"
#include "game/Skinning.hpp"
#include "formats/asura/Npc.hpp"
#include "formats/image/Image.hpp"
#include "frontend/Profile.hpp"
#include "render/Rasterizer.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <deque>
#include <filesystem>
#include <functional>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace jddvd {

class AssetBrowser {
public:
    // Stops the game's clock and its sounds while an in-game menu is open.
    // Page 0x1D's objectives list, inside the menu area.
    void drawObjectivesList(const SDL_FRect& area);
    void setPaused(bool paused);
    enum class Mode { Textures, Sounds, Models, Levels, Animations };

    AssetBrowser(SDL_Renderer* renderer, const asura::ResourceIndex& index);
    ~AssetBrowser();
    AssetBrowser(const AssetBrowser&) = delete;
    AssetBrowser& operator=(const AssetBrowser&) = delete;

    // `repeat`: a key-repeat event (held key); jump ignores those.
    void handleKey(SDL_Keycode key, bool repeat = false);
    void setMode(Mode mode);
    // Jump to the first resource whose name (for animations: the HCAN's own
    // name) contains `text`, case-insensitive. Returns false when none does.
    bool selectByName(std::string_view text);
    // Adds the loose Bink files under `root` (music and cutscene speech) to
    // the Sounds tab.
    void addLooseFiles(const std::filesystem::path& root);
    // "<n>/<count> <name>" for the current resource, for the log.
    std::string currentLabel() const;
    void render(float width, float height);

    // Game view: the level alone, no browser text or markers. Used by the
    // front end for the menu background and to play a level.
    void setGameView(bool on) { gameView_ = on; }
    // Loads the level whose file name contains `level` (e.g. "sp_01.") and
    // walks from its start point. False when there is no such level.
    bool playLevel(std::string_view level);
    // Loads the level and looks out from its first start point with a slow
    // pan, nothing controllable (the menu background).
    bool showLevel(std::string_view level);
    // Music by track number (game/Music), as the original's FUN_004271e0.
    void music(std::uint32_t track, bool loop, float fade) { playMusic(track, loop, fade); }
    [[nodiscard]] std::uint32_t musicTrack() const { return music_ ? music_->current() : 0; }
    // Feeds the music streams and runs the fades; the engine calls it every
    // frame whether or not the browser draws (the title screen does not).
    void updateMusic();
    [[nodiscard]] bool walking() const { return walk_; }
    // In the game view, walk mode reads the keys, mouse sensitivity and
    // invert from this profile (owned by the front end); null = browser keys.
    void setControls(const frontend::Profile* profile) { controls_ = profile; }
    void setHudFont(const ui::UiFont* f) { hud_.setFont(f); }
    // Game input while playing: mouse look and bound button presses.
    void handleGameEvent(const SDL_Event& e);

private:
    [[nodiscard]] const std::vector<const asura::ResourceEntry*>& list() const;
    void select(long long index);
    void loadCurrent();
    void playCurrent();
    void clearLoaded();
    SDL_Texture* uploadTexture(const image::Image& img);
    void renderTexture(float w, float h, float top);
    void renderModel(float w, float h, float top);
    void renderRaster(const std::vector<std::array<float, 3>>& view, float w, float h, float top, float focal, float nearZ, bool levelTextured,
                      const std::function<std::array<float, 3>(const std::array<float, 3>&)>& toView);
    void frameGeometry();
    void loadLevel(const asura::ResourceEntry& emodEntry);
    void loadMaterialTextures();
    void clearMaterialTextures();

    SDL_Renderer* renderer_;
    const asura::ResourceIndex& index_;
    std::vector<const asura::ResourceEntry*> textures_, sounds_, models_, levels_, animations_;
    std::unordered_map<std::string, const asura::ResourceEntry*> textureByStem_;
    Mode mode_ = Mode::Textures;
    long long cursor_ = 0;
    std::string status_;

    // texture mode
    SDL_Texture* texture_ = nullptr;
    image::Image info_;

    // model and level modes: what is drawn
    std::optional<asura::Mesh> mesh_;
    std::optional<asura::Emod> level_;
    std::vector<std::array<float, 3>> positions_;
    std::vector<std::array<float, 2>> uvs_;
    std::vector<std::array<std::uint32_t, 3>> triangles_;
    std::vector<SDL_FColor> triangleColors_; // per triangle when set (level structure)
    std::vector<std::array<float, 3>> vertexGloss_; // per vertex when set: the model shader's gloss colour (characters)
    std::optional<image::Image> glossLookup_;       // stage 1 of the model pixel shader (specularshader4.dds; inferred)
    bool glossLookupTried_ = false;
    std::vector<SDL_FColor> vertexColours_;  // per vertex when set (level mesh: baked lighting, as stored)
    std::vector<std::uint32_t> triangleMaterials_;
    std::vector<SDL_Texture*> materialTextures_; // by material index
    std::vector<const asura::ResourceEntry*> textLists_; // TEXT chunks in the level's container
    std::size_t textChoice_ = 0;
    bool textChoiceAuto_ = true;
    bool showStructure_ = false;
    std::optional<asura::LevelMesh> levelMesh_;
    std::string levelInfo_;
    float zoom_ = 1.0f, pitch_ = -0.35f;
    int lighting_ = 2;             // level vertex colours: 0 off, 1 as stored, 2 doubled
    bool fly_ = false;             // free-fly perspective camera (levels)
    bool gameView_ = false;
    bool backdrop_ = false;        // showLevel(): camera pans by itself
    float backdropYaw_ = 0.0f, backdropTime_ = 0.0f;
    std::array<float, 3> camPos_{};
    float camYaw_ = 0.0f, camPitch_ = 0.0f;
    const frontend::Profile* controls_ = nullptr;
    // Level view renderer: depth-buffered software rasterizer (F switches
    // to the old painter's sort for comparison).
    bool raster_ = true;
    render::Rasterizer rasterizer_;
    std::vector<render::Texture> rasterTextures_; // per material, alongside materialTextures_
    SDL_Texture* rasterTarget_ = nullptr;
    int rasterW_ = 0, rasterH_ = 0;
    // The level's sky box (SKYB): one texture per face in SkyBox::Face order,
    // drawn around the camera behind everything (raster renderer only).
    std::array<render::Texture, 6> skyTextures_{};
    bool sky_ = false, showSky_ = true;
    std::string skyInfo_;
    void loadSky(const std::filesystem::path& container);
    void drawSky(float cosYaw, float sinYaw, float cosPitch, float sinPitch);
    // Is the action bound to `slot` held (key or mouse button)?
    [[nodiscard]] bool held(frontend::Bind slot) const;
    Uint64 lastFrameTicks_ = 0;
    // The game's clock: milliseconds like SDL_GetTicks, stopped while the
    // game is paused (an in-game menu is open: the original pauses play
    // and sounds, 0x486240).
    [[nodiscard]] Uint64 gameTicks() const;
    bool paused_ = false;
    Uint64 pausedAt_ = 0, pausedFor_ = 0;
    void updateFlyCamera();
    std::array<float, 3> center_{};
    float radius_ = 1.0f;
    SDL_Texture* modelTexture_ = nullptr;
    std::string modelTextureName_;
    bool useTexture_ = true, flipV_ = false, zUp_ = false, spin_ = true;
    float yaw_ = 0.0f;
    std::vector<SDL_Vertex> scratch_;

    SDL_AudioStream* stream_ = nullptr;
    std::deque<asura::ResourceEntry> looseFiles_; // stable addresses for sounds_

    // Level ambience: the level's placed sound emitters (PHON), whose sounds
    // the SNDN list names. H toggles them; volume follows the camera distance.
    void loadLevelSounds(const std::filesystem::path& container);
    void startAmbience();
    void stopAmbience();
    void updateAmbience();
    std::unique_ptr<AudioMixer> mixer_;
    // Music (engine/MusicPlayer): played by track number as the original's
    // message 0x35; J in the Levels tab steps through the track table.
    std::unique_ptr<MusicPlayer> music_;
    Uint64 musicTicks_ = 0;
    std::uint32_t browseTrack_ = 0;
    bool playMusic(std::uint32_t track, bool loop, float fade);
    void stopMusic(float fade);
    // A stored message (SMSG) delivered to the level: only the music change
    // (0x35: f32 fade, u8 track, u8 loop; FUN_0043c9d0) is handled so far.
    void deliverMessage(const asura::StoredMessage& m, std::uint32_t sender = 0);
    asura::SoundBank bank_; // speech ids, level sound ids and mappings
    std::vector<asura::SoundEmitter> emitters_;
    // The emitters as the original runs them (game/Ambience.hpp): on/off
    // (flag bit 4, ambient switches), timers, the voice each holds (-1 none).
    std::vector<game::AmbientEmitter> ambient_;
    std::vector<int> ambientVoices_;
    std::vector<std::shared_ptr<const AudioClip>> ambientClips_;
    std::vector<std::string> ambientNames_; // the sound each plays, for the log
    std::vector<bool> ambientLogged_;
    Uint64 ambienceTicks_ = 0;
    std::uint32_t ambienceRandom_ = 0x2545F491;
    bool ambience_ = false;
    // The level's environment effect (esfx): its points, drawn with X.
    std::vector<std::array<float, 3>> effectPoints_;
    std::array<float, 3> effectColour_{};
    std::string effectInfo_;
    bool showEffects_ = false;
    // Level entities (ENTI): N cycles which type is shown (off, all, each
    // type), U moves the camera (or the walking player) to the next one.
    void loadLevelEntities(const std::filesystem::path& container);
    void cycleEntityFilter();
    void gotoNextEntity();
    [[nodiscard]] bool entityShown(const asura::Entity& e) const;
    std::vector<asura::Entity> entities_;
    GameHud hud_;            // the original's HUD (docs/HUD.md)
    Uint64 hudTicks_ = 0;
    std::uint32_t hudElements_ = 0xFFFFFFFFu; // hud+0x194, set by message 0x800B to player 1
    game::Script script_; // the level's stored lists and scripted entities
    std::vector<asura::LogicRecord> logic_; // the level's logic records (timers, volumes, relays, ...)
    std::vector<std::uint32_t> entityTypes_; // distinct placed types, sorted
    int entityFilter_ = -2;                  // -2 hidden, -1 all, else an index into entityTypes_
    std::size_t entityCursor_ = 0;
    // Start points (STPS): green markers; O moves to the next one, and walk
    // mode (P) starts on index 0, the single-player start.
    void gotoNextStart();
    [[nodiscard]] const asura::StartPoint* playerStart() const;
    std::vector<asura::StartPoint> startPoints_;
    std::size_t startCursor_ = 0;
    // Walk mode (P in the Levels tab): a character with collision against the
    // level's EMOD, stepped at a fixed 60 Hz whatever the frame rate.
    void toggleWalk();
    bool walk_ = false;
    game::CollisionWorld walkWorld_;
    std::filesystem::path walkContainer_;
    game::Character player_;
    game::MoveInput walkInput_;
    bool crouchToggled_ = false; // the profile's "crouch toggles" setting
    game::FixedStep walkClock_;               // the simulation's 60 Hz steps
    game::Vec3 prevEye_{};                     // the eye before the last step (for drawing between steps)
    std::uint64_t walkTicks_ = 0;
    std::string soundInfo_;

    // Characters, combat and the first-person weapon (src/engine/LevelPlay.cpp).
    // Character entities (ENTI 0x8001) become actors drawn with their model
    // (NPC template -> character index -> PCChars/<name>.asr), appended
    // after the level's own triangles so the collision keeps to the level.
    struct ActorMesh {
        std::vector<std::array<float, 3>> local;          // engine space, feet at 0, facing -z
        std::vector<std::array<float, 2>> uv;
        std::vector<std::array<std::uint32_t, 3>> tris;
        std::uint32_t material = 0;                       // slot in rasterTextures_
        float height = 1.8f;
        // Skinning: the raw vertices (data space), the model's skeleton and
        // its bind pose, and the clips found for it (indices into clips; -1
        // none). The clip choice by name is ours until ATBL is decoded.
        std::vector<asura::MeshVertex> verts;
        std::optional<asura::Skeleton> skeleton;
        game::Pose bind;
        float feet = 0;                                   // engine y of the lowest bind vertex
        std::vector<asura::Animation> clips;
        using ClipSet = game::ClipSet;
        ClipSet unarmed, armed;                           // HANDS EMPTY; ONE HANDED WEAPON NEUTRAL
        std::string clipSource;                           // the ATBL table the clips came from, if any
        std::unordered_map<std::string, int> clipByName;  // cutscene clips loaded by name (-1: not usable)
        // Multi-part models (props): the part, and so the bone, of every
        // vertex, whose vertices are about that bone (the original draws
        // part i at bone i, 0x4726D0), and each triangle's material slot.
        bool multiPart = false;
        std::vector<std::uint32_t> partOf;
        std::vector<std::uint32_t> triMaterial;
    };
    struct ActorDraw {
        const ActorMesh* mesh = nullptr;
        std::uint32_t firstVertex = 0;
        std::size_t firstTriangle = 0, triangleCount = 0;
        int clip = -1;                                    // playing now
        float animTime = 0;
        float jaw = 0;                                    // mouth opening 0..1 while speaking (ours)
        std::array<float, 3> lastPosition{};
        float speed = 0;                                  // smoothed, units a second
    };
    // Placed objects whose model hash names a rigid mesh: props (type 7)
    // become part of the level (drawn and solid); the other types are drawn
    // as movers that slide open when the player comes near (doors, until
    // the original's door logic is traced).
    struct PropMesh {
        std::vector<std::array<float, 3>> pos; // data space
        std::vector<std::array<float, 3>> normal; // data space
        std::vector<std::array<float, 2>> uv;
        std::vector<std::array<std::uint32_t, 3>> tris;
        std::uint32_t material = 0;
    };
    // A placed object with a model other than a solid prop. Movers (ENTI
    // 0x13: doors, lifts) move between their closed and open positions when
    // sent messages 3 open, 4 close, 0xB lock, 0xC unlock, as the original
    // (docs/SCRIPTING.md "Movers"); nothing else moves.
    struct MoverDraw {
        std::uint32_t firstVertex = 0;
        std::size_t firstTriangle = 0, triangleCount = 0;
        std::vector<std::array<float, 3>> base; // engine space, at the placement
        std::array<float, 3> centre{}, lo{}, hi{}; // bounds at the placement
        float height = 0;
        std::uint16_t type = 0;
        std::uint32_t id = 0;
        bool mover = false;
        std::array<float, 3> path{}; // closed to open, engine space
        float time = 0;              // seconds for a full trip
        float open = 0;              // 0 closed .. 1 open
        std::uint32_t flags = 0;     // 1 locked, 2 open, 4 moving, 8 denied
        bool usable = false;         // object flags bit 0: Action opens and closes it
        std::array<std::uint32_t, 9> sounds{};
        std::vector<std::uint32_t> linked;
        std::vector<std::pair<std::uint16_t, std::uint16_t>> events;
        // Lifts (ENTI 0x15, docs/SCRIPTING.md "Lifts"): the path it runs
        // on (engine space), where the model was placed on it, how far it
        // has moved from there, its three sounds and its own triangles
        // (unmoved) to stand on.
        bool lift = false;
        game::LiftPath liftPath;
        std::array<float, 3> placedAt{}, shift{};
        std::array<std::uint32_t, 3> liftSounds{};
        std::shared_ptr<game::CollisionWorld> floor;
        int liftVoice = -1; // the running sound's looping voice while it moves
    };
    std::unordered_map<std::uint32_t, std::size_t> moverById_;
    // Placed objects drawn by a multi-part model and its clips (the model
    // block names both by hash; src/engine/PlacedAnims.cpp): SP_00's lift
    // buttons (ENTI 0x17). Message 8 plays a clip (0x451110); buttons are
    // pressed with Action (use kind 1, use 0x452FB0) or message 5.
    struct PlacedAnim {
        std::uint32_t id = 0;
        std::uint16_t type = 0;
        ActorMesh* mesh = nullptr;
        std::uint32_t firstVertex = 0;
        std::array<float, 3> position{};          // engine space
        std::array<float, 4> rotation{0, 0, 0, 1}; // data space
        std::array<float, 3> lo{}, hi{};          // engine space, as last posed
        int clip = -1, prevClip = -1;
        float time = 0, prevTime = 0, blend = 0;   // blend: seconds the switch takes
        bool loop = true, prevLoop = true;
        bool dirty = true;
        bool hidden = false;                       // a pickup that was taken
        bool sizeLogged = false;
        bool rest = false;     // on its first pose, move so its lowest point is at restOnY
        bool layFlat = false;  // before that, turn so its thinnest side is down (a settled pickup)
        float restOnY = 0;
        bool button = false;
        std::uint32_t buttonFlags = 0, buttonSound = 0;
        std::uint16_t buttonList = 0xFFFF, buttonListOff = 0xFFFF;
        std::vector<std::pair<std::uint16_t, std::uint16_t>> events;
    };
    std::vector<PlacedAnim> placedAnims_;
    std::unordered_map<std::uint32_t, std::size_t> placedAnimById_;
    bool spawnPlacedAnim(const asura::Entity& e);
    void updatePlacedAnims(float dt);
    int placedAnimClip(PlacedAnim& p, std::uint32_t hash);
    bool placedAnimMessage(std::uint32_t id, std::uint16_t type, std::span<const std::byte> payload);
    void pressButton(PlacedAnim& p, std::string_view why);
    // The floor under `feet` on a lift: true with its height when a lift's
    // top is within `above` over the feet or `below` under them.
    bool liftFloor(const std::array<float, 3>& feet, float above, float below, float& y) const;
    // Stand a body on any lift it is on (the lifts are not in walkWorld_).
    void standOnLifts(std::array<float, 3>& feet, std::array<float, 3>* velocity, bool* grounded) const;
    // Cutscenes (src/engine/Cutscenes.cpp, docs/SCRIPTING.md "Cutscenes"):
    // the level's CUTS chunks, one player each, the models of their model
    // actors (drawn only while their cutscene plays) and the type 3
    // triggers that start them.
    std::vector<asura::Cutscene> cutscenes_;
    std::vector<game::CutscenePlayer> cutscenePlayers_;
    struct CutsceneModel {
        std::size_t scene = 0, actor = 0;
        ActorMesh* mesh = nullptr;
        std::uint32_t firstVertex = 0;
    };
    std::vector<CutsceneModel> cutsceneModels_;
    std::unordered_map<std::uint32_t, std::size_t> cutsceneTriggers_; // trigger entity id -> cutscene
    // Beams from cutscene events of type 9, shown while their cutscene
    // plays (the original's beam pool, 0x41D6B0; drawn by 0x480720 with
    // specialfx\beams.bmp).
    struct ActiveBeam { std::size_t scene = 0; const asura::CutsceneEvent* event = nullptr; };
    std::vector<ActiveBeam> beams_;
    render::Texture beamTexture_;
    bool beamTextureTried_ = false;
    void queueBeams(const std::function<std::array<float, 3>(const std::array<float, 3>&)>& toView);
    // Particle emitters (ENTI 0xA, docs/EFFECTS.md), stepped with the
    // script and drawn from specialfx\partclfx.tga.
    std::vector<game::ParticleEmitter> particles_;
    std::unordered_map<std::uint32_t, std::size_t> particleById_;
    render::Texture particleTexture_;
    bool particleTextureTried_ = false;
    void stepParticles(float dt);
    void queueParticles(const std::function<std::array<float, 3>(const std::array<float, 3>&)>& toView);
    // The menu's camera cycle (front end 0x490E87): every 5 s the current
    // "cam N" trigger gets message 4 and the next one message 3.
    std::size_t menuCamera_ = 0;
    float menuCameraTimer_ = 0;
    void stepMenuCameras(float dt);
    void sendToCutsceneTrigger(std::string_view name, std::uint16_t message);
    std::string cutsceneInfo_;
    void loadCutscenes(const std::filesystem::path& container);
    void spawnCutsceneModels();
    void playCutscene(std::size_t scene, std::string_view why);
    void stepCutscenes(float dt);
    void updateCutsceneGeometry();
    bool cutsceneCamera();
    // In a level: a playing cutscene with a camera takes the view and the
    // player's controls (docs/CUTSCENES.md 7.1-7.2).
    [[nodiscard]] bool cutsceneViewActive() const;
    void cutsceneEvents(std::size_t scene, const std::vector<const asura::CutsceneEvent*>& events);
    bool skipCutscenes();
    void drawLetterbox(float w, float h) const;
    bool cutsceneView_ = false, cutsceneLetterbox_ = false;
    float viewYawBeforeCutscene_ = 0, viewPitchBeforeCutscene_ = 0;
    std::unique_ptr<MusicPlayer> cutsceneSpeech_; // the cutscene's speech track (a Bink stream, as music)
    std::size_t cutsceneSpeechScene_ = static_cast<std::size_t>(-1);
    int cutsceneClip(ActorMesh& mesh, const std::string& anim);
    // A multi-part model (mesh id 5) by name, with the skeleton named after
    // it in the same file; null when there is none.
    const ActorMesh* multiPartMesh(const std::string& model);
    const ActorMesh* modelMesh(const std::string& model, bool skinned);
    void indexSkinnedModels();
    std::uint32_t skinnedMaterial(const asura::ResourceEntry& entry, const std::string& key, bool firstInFile = true);
    const ActorMesh* multiPartActor(const std::string& key, std::optional<ActorMesh>& slot);
    void shadeActor(const game::Actor& a, const ActorDraw& d, const game::Pose* parts);
    static void posePartsInto(const ActorMesh& m, const game::Pose& pose, std::vector<game::Vec3>& out);
    // The first-person arms and gun (engine/ViewArms.cpp, game/ViewArms).
    struct ViewPart {
        ActorMesh* mesh = nullptr;
        std::string name;                  // the model's name
        int clip = -1, prevClip = -1;      // into mesh->clips
        float time = 0, prevTime = 0;
        bool loop = true, prevLoop = true;
        float blend = 0;                   // seconds to blend from the previous clip
    };
    std::array<ViewPart, 3> viewParts_{};  // game::kHudRightArm, kHudLeftArm, kHudWeapon
    game::HudClipTable hudClips_;
    game::ViewBob viewBob_;
    std::uint32_t viewAction_ = 0, viewWeaponId_ = 0;
    bool viewArmsTried_ = false, viewBoundsLogged_ = false;
    void ensureClipLibrary();
    void resetViewArms();
    void loadViewArms();
    void playViewAction(std::uint32_t action, bool loop, float blend);
    void stepViewArms(float dt, float groundSpeed);
    bool queueViewArms();
    // The raster texture slot for a material of the level's material table
    // (beyond the Env mesh's own, made on first use).
    std::uint32_t levelMaterialSlot(std::uint32_t material);
    std::vector<game::ModelLight> modelLights_; // the level's LITE lights that light models
    float cutsceneFov_ = 0; // the menu view's field of view from a playing cutscene camera (0: none)
    std::vector<std::string> levelTextureNames_;
    std::vector<asura::Material> levelMaterials_;
    std::unordered_map<std::uint32_t, std::uint32_t> levelExtraSlots_;
    // The raster slot for material `material` as a model stored at `model`
    // sees it: an entry of the last MTRL before it in its file, whose
    // texture is an entry of the last TEXT before that MTRL (0x483BF0 reads
    // the rigid mesh's material through 0x4045C0; 0x438F90 resolves each
    // MTRL entry through the texture table when it loads).
    std::uint32_t fileMaterialSlot(const asura::ResourceEntry& model, std::uint32_t material);
    std::map<std::pair<std::string, std::uint64_t>, std::uint32_t> fileMaterialSlots_;
    void moverMessage(std::uint32_t id, std::uint16_t type, bool relayed, std::span<const std::byte> payload = {});
    void pushOutOfMovers(std::array<float, 3>& feet, float radius, float height) const;
    // The original's use ray (0x4AE100, 0x4AB6F0): 2.0 units from the eye
    // along the view; the first entity it meets.
    struct UseHit {
        enum class Kind { Nothing, Mover, Actor, Object } kind = Kind::Nothing;
        std::size_t index = 0;
    };
    [[nodiscard]] UseHit useRay() const;
    [[nodiscard]] int aimedPickup() const;
    bool fireWasHeld_ = false; // fire was down last step (the log's press)
    [[nodiscard]] int useKind(const UseHit& h) const;
    asura::NavGraph navGraph_; // the level's NAV1
    int usePrompt_ = 0;      // the prompt index (0x5F10E4 table), 0 = none
    float useTimer_ = 0;     // the ray runs every 0.1 s
    UseHit useHit_;          // what the last ray met (its box gets the HUD's corners)
    void hudUseBox(HudState& s) const;
    void moverEvent(const MoverDraw& d, std::uint16_t event);
    void actorMessage(std::uint32_t id, const asura::StoredMessage& m);
    // NPC orders (engine/NpcOrders.cpp): the AI blocks of the level's
    // characters by entity id, the starting stacks they give, and the
    // per-step run of the current order.
    std::unordered_map<std::uint32_t, asura::CharacterAi> characterAi_;
    std::unordered_map<std::uint32_t, asura::CharacterTail> characterTail_;
    void reportActorEnds();
    void startingOrders(game::Actor& a);
    void stepOrders(float dt);
    void walkRoute(game::Actor& a, game::Actor::Order& o, float dt);
    // One step towards `to`; false when a wall or a missing floor stops it.
    // With `drop`, a ledge is no stop: the character steps off onto the
    // floor below (within 8 units).
    bool stepTowards(game::Actor& a, const game::Vec3& to, float dt, bool drop = false, const char** why = nullptr, float speed = 0);
    bool floorUnder(const game::Vec3& feet, float above, float below, float& y) const;
    // A follower's next point towards the player along the NAV1 graph.
    game::Vec3 followTarget(game::Actor& a, bool& drop);
    // Props (type 7) the script destroys (0x8007) or removes (2): the
    // vertices each one added to the level, to take it out of the view and
    // the collision (engine/NpcOrders.cpp, docs/SCRIPTING.md 7b).
    struct PropRange {
        std::uint32_t firstVertex = 0, vertexCount = 0;
        std::vector<std::pair<std::uint16_t, std::uint16_t>> events;
        bool removed = false;
    };
    std::unordered_map<std::uint32_t, PropRange> propRanges_;
    bool propMessage(std::uint32_t id, std::uint16_t type);
    // Breakables (engine/Breakables.cpp, docs/SCRIPTING.md 7c): the moving
    // targets (ENTI 0x8007) and props whose mesh names a FRAG set. Shots
    // take their health; at 0 they die as 0x4B1CD0 does: their event-3
    // lists, then the set's replacement model in their place or, without
    // one, gone; the set's other pieces fly out (0x41F9E0).
    struct DebrisPiece {
        std::uint32_t firstVertex = 0;
        std::vector<std::array<float, 3>> local; // engine space, about the piece's start
        std::array<float, 3> start{}, position{}, velocity{}, axis{0, 1, 0};
        float angle = 0, spin = 0;
        bool flying = false;
    };
    struct Breakable {
        std::uint32_t id = 0;
        std::uint16_t type = 0;
        bool solid = false, dead = false, removed = false;
        float health = 0;
        std::uint32_t meshHash = 0, firstVertex = 0;
        std::vector<std::array<float, 3>> base; // engine space at the placement
        std::uint32_t replacementFirst = 0;
        std::vector<std::array<float, 3>> replacementBase;
        std::array<float, 3> placed{}, at{}, lo{}, hi{}; // lo/hi: the box at the placement
        std::array<float, 4> rotation{0, 0, 0, 1};
        std::array<float, 6> bounds{};
        bool hasBounds = false;
        const asura::FragmentSet* frag = nullptr;
        std::vector<DebrisPiece> debris;
        std::vector<std::pair<std::uint16_t, std::uint16_t>> events;
        std::vector<std::array<float, 4>> points; // targets: x, y, z (as `placed`), speed
        std::uint32_t mode = 0, point = 0;
    };
    std::vector<Breakable> breakables_;
    std::unordered_map<std::uint32_t, std::size_t> breakableById_;
    std::unordered_map<std::string, asura::ShapeBreak> shapeBreaks_;       // "<level stem>|<mesh hash>"
    std::unordered_map<std::string, asura::FragmentSet> fragmentSets_;     // "<level stem>|<key>"
    bool breakDataLoaded_ = false;
    std::mt19937 breakRandom_{0x46524147u};
    void loadBreakData();
    const asura::ShapeBreak* shapeBreakFor(std::uint32_t meshHash) const;
    const asura::FragmentSet* fragmentSetFor(std::uint32_t key) const;
    std::uint32_t appendRigid(const PropMesh& m, const std::array<float, 3>& position, const std::array<float, 4>& rotation,
                              std::vector<std::array<float, 3>>* placedOut);
    bool registerBreakable(const asura::Entity& e, std::uint32_t firstVertex, std::uint32_t vertexCount, bool solid);
    void allocateDebris();
    void shootBreakables(const std::array<float, 3>& from, const std::array<float, 3>& dir, float reach, float damage);
    bool breakableMessage(std::uint32_t id, std::uint16_t type, std::span<const std::byte> payload);
    void killBreakable(Breakable& b, const char* why);
    void showBreakable(Breakable& b);
    void updateBreakables(float dt);
    void rebuildCollision();
    void playerMessage(const asura::StoredMessage& m);
    // Script speech and text (engine/Speech.cpp, docs/SCRIPTING.md 6-7):
    // the main string table (LTXT, table 0) and the named PTXT tables by
    // key, the tannoys (ENTI 0x8016) and the voices they hold.
    asura::StringTable mainText_;
    std::unordered_map<std::uint32_t, asura::StringTable> textTables_;
    bool textLoaded_ = false;
    void loadTextTables();
    [[nodiscard]] std::string scriptText(std::uint32_t table, std::uint32_t line) const;
    struct Tannoy {
        std::uint32_t entityId = 0;
        asura::TannoyRecord rec;
        std::array<float, 3> position{};
        int voice = -1;
    };
    std::vector<Tannoy> tannoys_;
    std::unordered_map<std::uint32_t, std::size_t> tannoyById_;
    void tannoyMessage(Tannoy& t, std::uint16_t type);
    // Objectives and marker points (engine/ObjectivesPlay.cpp).
    game::Objectives objectives_;
    struct Marker {
        std::uint32_t id = 0;
        asura::MarkerRecord rec;
        std::array<float, 3> position{};
        bool visible = false, removed = false;
    };
    std::vector<Marker> markers_;
    std::unordered_map<std::uint32_t, std::size_t> markerById_;
    float lawMeter_ = 50;    // player +0xF8 (inferred), what objective rewards add to
    int missionState_ = 0;   // 1 complete, -1 failed (DAT_0066C3D8)
    // The story's next level once this one is done (game/Campaign): set on
    // the frame play decides it, loaded by updateFlyCamera after its steps.
    float levelEndTimer_ = 0;
    std::string pendingLevel_;
    [[nodiscard]] std::string currentLevelStem() const;
    void finishLevel(std::string_view why);
    std::array<float, 5> hudProj_{1, 0, 0, 1, 1}; // focal, centre x, centre y, screen w, h (pixels)
    void resetObjectives();
    void loadObjectives(const std::filesystem::path& container);
    void addMarker(const asura::Entity& e, const asura::MarkerRecord& rec);
    bool markerMessage(std::uint32_t id, std::uint16_t type);
    [[nodiscard]] std::optional<std::array<float, 3>> entityPosition(std::uint32_t id) const;
    void hudMarkers(HudState& s) const;

    // Plays speech `id` (a speech-list id), at `at` with the near / far
    // fall-off when far > 0, else at full volume. The voice, or -1.
    int playSpeech(std::uint32_t id, const std::array<float, 3>* at, float nearD, float farD);
    void playHudSound(std::uint32_t id);
    void hudText(int type, std::uint32_t line, std::uint32_t table);
    [[nodiscard]] bool subtitlesOn() const;
    std::size_t worldSpaceMeshes_ = 0;
    std::unordered_map<std::string, std::shared_ptr<const AudioClip>> oneShotClips_;
    int playSoundAt(std::uint32_t id, const std::array<float, 3>& at, bool loop = false);
    [[nodiscard]] float soundGainAt(const std::array<float, 3>& at) const;
    [[nodiscard]] float sfxVolume() const; // placed meshes whose vertices were already in level space
    void spawnProps(bool solid);
    void spawnGlass();
    const PropMesh* propMesh(std::uint32_t hash);
    void updateMovers(float dt);
    std::unordered_map<std::uint32_t, const asura::ResourceEntry*> rigidByHash_;
    std::unordered_map<std::string, const asura::ResourceEntry*> rigidByLevelHash_; // "<level stem>|<hash>"
    bool rigidIndexed_ = false;
    std::unordered_map<std::uint32_t, std::optional<PropMesh>> propMeshes_;
    std::vector<MoverDraw> movers_;
    std::string propInfo_;
    std::size_t propsSolid_ = 0, propsMissing_ = 0;
    void spawnActors();
    const ActorMesh* actorMesh(const std::string& model);
    void updateActorGeometry();
    void findActorClips(ActorMesh& mesh, const std::filesystem::path& container);
    std::vector<const asura::ResourceEntry*> hcanEntries_;  // every HCAN, for actor clips
    game::ClipLibrary clipLibrary_;                        // names, loader and every ATBL, for actor clips
    Uint64 actorAnimTicks_ = 0;
    std::size_t skinnedActors_ = 0;
    void loadViewWeapon();
    void stepGame(float dt);
    void gameAction(frontend::Bind slot);
    void respawnPlayer();
    void queueViewWeapon();
    void queuePickups();
    void drawGameHud(float w, float h);
    std::vector<asura::NpcTemplate> npcTemplates_;
    bool npcLoaded_ = false;
    std::unordered_map<std::string, std::optional<ActorMesh>> actorMeshes_;
    std::unordered_map<std::string, std::vector<const asura::ResourceEntry*>> skinnedByContainer_, texturesByContainer_;
    std::vector<game::Actor> actors_;
    std::vector<game::Pickup> pickups_;
    void spawnItemSpawner(const asura::Entity& e);
    void restSpawnedItems();
    // The gun's world model (the multi-part model in its own file that is
    // not the first-person one) placed as object `id`; its name, or empty.
    std::string spawnGunModel(game::Weapon weapon, std::uint32_t id, const std::array<float, 3>& position);
    // Rests a loose gun on the first surface below it (and its model).
    void restPickup(game::Pickup& pk, std::uint32_t modelId);
    // Gives every loose gun without one its world model (dropped, swapped).
    void modelLooseGuns();
    std::uint32_t nextLooseGunId_ = 0xFFF00000u; // ours: ids for dropped guns' models
    bool spawnerMessage(std::uint32_t id, std::uint16_t type);
    std::unordered_set<std::uint32_t> scriptEnables_; // targets some stored list sends message 3
    std::vector<bool> actorDropped_; // whether an actor's gun has been dropped
    std::vector<ActorDraw> actorDraws_;
    std::size_t levelTriangles_ = 0;
    // The Env objects as drawn: their vertex and triangle ranges, for the
    // original's per-object visibility (MLIN lists, game/LevelVisibility).
    struct LevelObjectRange {
        std::uint32_t firstVertex = 0, vertexCount = 0;
        std::size_t firstTriangle = 0, triangleCount = 0;
    };
    std::vector<LevelObjectRange> levelObjects_;
    game::LevelVisibility visibility_;
    // +1 or -1: the winding (in engine space) that faces the way the Env
    // normals point; the other one is culled, as the original's level pass
    // draws with back-face culling on (0x4799A0 mode 1). 0 = no culling.
    float frontWinding_ = 0;
    bool cullObjects_ = true; // F8 toggles (ours, for comparing)
    bool culling_ = false;    // this frame's level view culls
    // Frame timing of the level view, logged every 5 s (ours, to measure).
    struct FrameStats {
        double transform = 0, queue = 0, raster = 0, present = 0; // seconds, summed
        std::size_t frames = 0, triangles = 0;
        std::size_t particles = 0, particlesDrawn = 0, particlesBehind = 0; // summed over the frames
        std::uint64_t since = 0;
    } frameStats_;
    game::Rules rules_;
    // Dredd's shouts and the rap sheet (game/RapSheet, docs/GAMEPLAY.md).
    game::PlayerSpeech playerSpeech_;
    int playerVoice_ = -1;            // the player's speech request (player +0xA4), while it plays
    std::mt19937 rapRandom_{0x52415053u};
    struct RapSheetShown {
        std::string name, sentence;
        std::vector<std::string> charges;
        float time = 0;               // hud+0x14C: seconds left
    } rapSheet_;
    void sayPlayerLine(std::uint32_t category, bool interrupt);
    void showRapSheet(const game::Actor& perp);
    void drawRapSheet(float w, float h, float dt);
    game::Player gamePlayer_;
    // The level's plrd for player 0 (asura::PlayerData), read at load; the
    // player starts the level with it (0x4ABD80).
    std::optional<asura::PlayerData> playerData_;
    void loadPlayerData(const std::filesystem::path& container);
    [[nodiscard]] game::Player startingPlayer() const;
    // Shows a level pickup's model while it is on the floor.
    void syncPickupModels();
    std::string actorInfo_, gameMessage_, gamePrompt_;
    game::Weapon viewWeaponFor_ = game::Weapon::None; // the gun whose HUD model is loaded
    float gameMessageTime_ = 0, weaponKick_ = 0, muzzleFlash_ = 0;
    bool showWeapon_ = true; // F7 toggles the first-person weapon
    std::vector<render::Vertex> weaponVerts_;                // view space
    std::vector<std::array<std::uint32_t, 3>> weaponTris_;
    std::vector<std::uint32_t> weaponMaterials_;
    std::vector<render::Texture> weaponTextures_;
    std::string weaponInfo_;

    // Animations: an HCAN played on the skeleton (HSKN) with the same bone
    // count from the same file, drawn as lines between joints.
    void loadAnimation(const asura::ResourceEntry& entry);
    void renderSkeleton(float w, float h, float top);
    std::optional<asura::Animation> anim_;
    std::optional<asura::Skeleton> animSkeleton_;
    // Decoded skeletons per container, so stepping through a file's
    // animations doesn't decode its HSKN chunks again each time.
    std::unordered_map<std::string, std::vector<asura::Skeleton>> skeletonCache_;
    const std::vector<asura::Skeleton>& skeletonsIn(const std::filesystem::path& container);
    std::string animationName(const asura::ResourceEntry& entry) const;
    // N / P: the next or previous animation that decodes and has a skeleton.
    void selectPlayable(int direction);
    std::string animInfo_;
    float animTime_ = 0.0f;
    bool animPlay_ = true, showBind_ = false;
    std::size_t animPacking_ = 0; // index into asura::rotationPackings(); K cycles
    Uint64 animTicks_ = 0;
};

} // namespace jddvd
