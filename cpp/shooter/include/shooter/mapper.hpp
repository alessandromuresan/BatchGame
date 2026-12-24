#pragma once
// Raw keys and pointer -> ShooterCommand. Bindings are per-user configuration and never
// leave the client; the server only ever sees commands.
#include <array>
#include <cstdint>
#include <optional>

#include "bg/client.hpp"
#include "bg/input.hpp"
#include "shooter/rules.hpp"

namespace shooter {

enum class ShooterAction : uint8_t { MoveUp, MoveDown, MoveLeft, MoveRight, Fire, Count };

class ShooterCommandMapper final : public bg::ICommandMapper<ShooterCommand> {
public:
    using Bindings = std::array<std::optional<ShooterAction>, bg::KeyCount>;

    ShooterCommandMapper();
    explicit ShooterCommandMapper(const Bindings& bindings);

    static Bindings defaultBindings();

    void consume(const bg::FrameEventBuffer& frame) override;
    ShooterCommand build(int tick) override;

private:
    Bindings bindings_;
    std::array<bool, bg::KeyCount> held_{};
    std::array<bool, bg::KeyCount> tapped_{}; // pressed during the frame, even if already released
    int pointerX_ = Config::WorldWidth / 2;
    int pointerY_ = Config::WorldHeight / 2;
};

} // namespace shooter
