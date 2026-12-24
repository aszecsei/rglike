#pragma once

#include <engine/scene.h>
#include <engine/world.h>
#include <engine/character_data.h>
#include <engine/ui/modal.h>
#include <ftxui/component/component.hpp>
#include <cstdint>
#include <memory>

class GameplayScene : public engine::Scene {
public:
    explicit GameplayScene(engine::Engine* engine, engine::CharacterCreationData character_data);
    ~GameplayScene() override = default;

    void update() override;
    ftxui::Component get_component() override;

    void on_enter() override;
    void on_exit() override;

private:
    // Helper methods for initialization
    void setup_ui();
    void add_initial_log_messages();

    // Carry out what a modal, or an attempt to open one, asked for.
    void apply_modal_result(engine::ui::ModalResult result);

    engine::CharacterCreationData character_data_;
    // Drives both town generation and the world's RNG, and is logged so a
    // game can be reproduced. Declared before world_, which is built from it.
    uint32_t seed_;
    engine::World world_;
    ftxui::Component component_;
    int log_width_ = 30;
    int stats_width_ = 28;

    // Takes all input while set.
    std::unique_ptr<engine::ui::Modal> modal_;
};
