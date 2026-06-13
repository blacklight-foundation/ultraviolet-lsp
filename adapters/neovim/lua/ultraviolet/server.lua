local M = {}

local path_separator = package.config:sub(1, 1)
local path_delimiter = path_separator == "\\" and ";" or ":"

local function trim(value)
    return (value or ""):match("^%s*(.-)%s*$")
end

local function filesystem()
    return vim.uv or vim.loop
end

local function is_file(file_path)
    local stat = filesystem().fs_stat(file_path)
    return stat ~= nil and stat.type == "file"
end

local function absolute_path(file_path)
    return vim.fn.fnamemodify(file_path, ":p")
end

local function executable_name()
    if path_separator == "\\" then
        return "uv-lsp.exe"
    end
    return "uv-lsp"
end

function M.resolve_server_path(configured_path)
    local configured = trim(configured_path)
    if configured ~= "" then
        local resolved = absolute_path(configured)
        if is_file(resolved) then
            return resolved
        end
        return nil, "Configured Ultraviolet language server path does not exist or is not a file: " .. configured
    end

    local environment_path = trim(vim.env.ULTRAVIOLET_LSP_SERVER)
    if environment_path ~= "" then
        local resolved = absolute_path(environment_path)
        if is_file(resolved) then
            return resolved
        end
        return nil, "ULTRAVIOLET_LSP_SERVER does not exist or is not a file: " .. environment_path
    end

    local discovered = vim.fn.exepath(executable_name())
    if discovered ~= "" then
        return discovered
    end

    return nil, "Ultraviolet language server not found. Set server_path, ULTRAVIOLET_LSP_SERVER, or put uv-lsp on PATH."
end

function M.server_environment(command, base_environment)
    local environment = vim.tbl_extend("force", {}, base_environment or {})
    if path_separator == "\\" then
        return environment
    end

    local runtime_directory = vim.fn.fnamemodify(command, ":h:h") .. path_separator .. "lib"
    if vim.fn.isdirectory(runtime_directory) == 0 then
        return environment
    end

    local name = "LD_LIBRARY_PATH"
    if filesystem().os_uname().sysname == "Darwin" then
        name = "DYLD_LIBRARY_PATH"
    end

    local current = environment[name]
    if current == nil or current == "" then
        environment[name] = runtime_directory
    else
        environment[name] = runtime_directory .. path_delimiter .. current
    end
    return environment
end

function M.target_profile(configured_profile)
    local configured = trim(configured_profile)
    if configured ~= "" then
        return configured
    end

    local environment_profile = trim(vim.env.ULTRAVIOLET_TARGET_PROFILE)
    if environment_profile ~= "" then
        return environment_profile
    end

    return nil
end

return M
