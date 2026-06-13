local server = require("ultraviolet.server")

local command, error_message = server.resolve_server_path()
if command == nil then
    error(error_message)
end

local target_profile = server.target_profile()
local settings = {}
if target_profile ~= nil then
    settings = {
        targetProfile = target_profile,
        ultraviolet = {
            languageServer = {
                targetProfile = target_profile,
            },
        },
    }
end

local config = {
    cmd = { command, "--stdio" },
    cmd_env = server.server_environment(command),
    filetypes = { "ultraviolet" },
    root_markers = { "Ultraviolet.toml", ".git" },
    settings = settings,
}

return config
