local server = require("ultraviolet.server")

local M = {}

local default_root_markers = { "Ultraviolet.toml", ".git" }

local function lsp_config(options)
    local command, error_message = server.resolve_server_path(options.server_path)
    if command == nil then
        vim.notify(error_message, vim.log.levels.ERROR)
        return nil
    end

    local target_profile = server.target_profile(options.target_profile)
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
        name = "ultraviolet",
        cmd = { command, "--stdio" },
        cmd_env = server.server_environment(command, options.env),
        filetypes = { "ultraviolet" },
        root_markers = options.root_markers or default_root_markers,
        settings = settings,
    }

    return vim.tbl_deep_extend("force", config, options.lsp or {})
end

function M.setup(options)
    options = options or {}
    vim.filetype.add({
        extension = {
            uv = "ultraviolet",
        },
    })

    local config = lsp_config(options)
    if config == nil then
        return
    end

    if vim.lsp.config ~= nil and vim.lsp.enable ~= nil then
        vim.lsp.config("ultraviolet", config)
        if options.enable ~= false then
            vim.lsp.enable("ultraviolet")
        end
        return
    end

    local group = vim.api.nvim_create_augroup("ultraviolet_lsp", { clear = true })
    vim.api.nvim_create_autocmd("FileType", {
        group = group,
        pattern = "ultraviolet",
        callback = function(event)
            local legacy_config = vim.deepcopy(config)
            if vim.fs ~= nil and vim.fs.root ~= nil then
                legacy_config.root_dir = vim.fs.root(event.buf, legacy_config.root_markers)
            end
            legacy_config.root_dir = legacy_config.root_dir or vim.fn.getcwd()
            vim.lsp.start(legacy_config, { bufnr = event.buf })
        end,
    })
end

return M
