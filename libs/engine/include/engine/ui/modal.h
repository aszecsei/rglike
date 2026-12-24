#pragma once

#include <engine/action.h>
#include <engine/world.h>
#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>
#include <memory>
#include <variant>

namespace engine::ui {

class Modal;

struct StayOpen {};
struct Close {};

// What to do after a modal handles an event, or after trying to open one:
// - StayOpen: change nothing
// - Close: close the modal
// - Modal: open this modal, replacing any current one
// - Action: close the modal, then run this as the player's action
using ModalResult =
    std::variant<StayOpen, Close, std::unique_ptr<Modal>, std::unique_ptr<Action>>;

// A window over the world view that takes all input while it is open. State
// that only matters while it is open belongs in the subclass. The scene closes
// modals on Esc, so on_event never sees that key.
class Modal {
public:
    virtual ~Modal() = default;

    [[nodiscard]] virtual ftxui::Element render(const World& world) const = 0;
    [[nodiscard]] virtual ModalResult on_event(const World& world, const ftxui::Event& event) = 0;
};

} // namespace engine::ui
