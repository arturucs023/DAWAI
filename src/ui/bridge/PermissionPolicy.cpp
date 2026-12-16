#include "ui/bridge/PermissionPolicy.hpp"

namespace daw::ui {

PermissionDecision PermissionPolicy::build(const daw::core::Dispatcher& dispatcher,
                                           const QString& command,
                                           const RequestOptions& options) {
    PermissionDecision decision;
    auto& ctx = decision.context;
    ctx.actor = kActor;
    ctx.permissions = {"read", "edit", "file", "export"};
    ctx.confirm = options.userConfirmed || options.confirmedDestructive;
    ctx.simulate = options.simulate;
    decision.confirmGranted = ctx.confirm;

    const daw::core::CommandSpec* spec = dispatcher.findSpec(command.toStdString());
    const bool needsDelete = spec && spec->permission == "delete";
    if (options.confirmedDestructive && needsDelete) {
        ctx.permissions.push_back("delete");
        decision.deleteGranted = true;
        ctx.confirm = true;
        decision.confirmGranted = true;
    }
    return decision;
}

bool PermissionPolicy::requiresDeletePermission(const daw::core::Dispatcher& dispatcher, const QString& command) {
    const daw::core::CommandSpec* spec = dispatcher.findSpec(command.toStdString());
    return spec && spec->permission == "delete";
}

bool PermissionPolicy::isDestructive(const daw::core::Dispatcher& dispatcher, const QString& command) {
    const daw::core::CommandSpec* spec = dispatcher.findSpec(command.toStdString());
    return spec && spec->destructive;
}

} // namespace daw::ui
