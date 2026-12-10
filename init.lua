-- this is the first file executed when the application starts
-- we have to load the first modules form here

-- updater
Services = {
    -- Runaria: konto zakłada się i odzyskuje na stronie (logowanie z 2FA idzie przez play.runaria.pl)
    -- Autoaktualizacja: adres i klucze podpisu są wkompilowane w program (g_aktualizacja), tu tylko włącznik.
    -- Opis: docs/runaria-aktualizacje.md.
    updater = "https://runaria.pl/klient/aktualizacja/", --./updater
    websites = "https://runaria.pl/account", --./client_entergame "Forgot password" i ./client_topmenu "konto"
    getCoinsUrl = "https://runaria.pl/shop", --./game_market
    -- Runaria: liczba graczy online i potwór/boss dnia na ekranie logowania (ten sam endpoint co logowanie)
    status = "https://play.runaria.pl/api/login", --./client_entergame -> client_topmenu, client_bottommenu
    -- Runaria: grafiki 15.25 tylko z runaria.pl (kopia sprawdzona hashami; skrypty/08-assety-klienta.sh w repo serwera).
    -- repository = false (nie nil), żeby nie było cichego przejścia na GitHub Releases.
    clientAssets = {
        enabled = true,
        manifestUrl = "https://runaria.pl/klient/assets.json",
        repository = false,
        installSounds = true,
        strictManifestSha256 = true,
        allowRawFallbackHashMismatch = false,
        allowMissingPackedRawFallback = false,
        preferArchive = false,
        fallbackToArchiveOnManifestFailure = false,
        installArchiveExtras = false,
        installPackagedFiles = false,
        -- ochrona: indeks z serwera nie może zmienić powyższych ustawień, hash manifestu przypięty w kliencie
        lockDescriptorSecurity = true,
        -- zapis do katalogu użytkownika (g_resources.getWriteDir()), nie do katalogu programu:
        -- Runaria.app na macOS i Program Files na Windows są tylko do odczytu
        installInWorkDir = false,
        -- pierwszy start: pobieranie bez pytania, z paskiem postępu, 16 plików naraz (każdy plik to osobne
        -- połączenie HTTPS, więc przy ~7 tys. małych plików liczy się równoległość; nginx pozwala na 20)
        autoDownload = true,
        downloadConcurrency = 16,
        allowedUrlPrefix = "https://runaria.pl/klient/",
        pinnedManifestSha256 = { [1525] = "5b2caa3e5709858fc60d107a213efa129b3d3d26fa78e607b763bd6f03b5dfe7" }
    }, -- ./client_assets
}

--- Enables or disables the entire server configuration block.
-- Set to `false` to disable all configuration below.
local ENABLE_SERVERS = true

---
-- @module Servers_init
-- Configuration table for all servers used by the system.
--
-- This entire block is conditionally enabled based on ENABLE_SERVERS.
-- When ENABLE_SERVERS == false, everything is ignored/disabled.
--

---
-- Server configuration system for multi-server or multi-world clients.
--
-- This structure allows a single client build to connect to multiple servers
-- without requiring duplicate client folders.
--
-- A server that hosts several worlds, or that provides a separate test environment,
-- can simply define additional entries inside this configuration table.
--
-- Instead of maintaining multiple client installations (one per world/server),
-- the client can switch between servers by selecting the desired configuration entry.
-- This simplifies testing, avoids redundant directories, and centralizes connection settings.
--
-- The ENABLE_SERVERS flag allows the entire configuration block to be enabled or disabled
-- without deleting or commenting out individual entries.
--

Servers_init = {}

if ENABLE_SERVERS then

    ---
    -- List of servers and their configuration parameters.
    -- Each entry defines port, protocol, and authentication options.
    -- @table Servers_init
    --
    Servers_init = {
        -- Runaria: jedyny serwer. Logowanie przez HTTPS (z weryfikacją certyfikatu) do strony,
        -- która zwraca klucz sesji i adres świata; potem gra na porcie 7172.
        ["https://play.runaria.pl/api/login"] = {
            port = 443,
            protocol = 1525,
            httpLogin = false,
            useAuthenticator = true
        }
    }
end

g_app.setName("Runaria");
g_app.setCompactName("runaria");
g_app.setOrganizationName("runaria");

g_app.hasUpdater = function()
    return (Services.updater and Services.updater ~= "" and g_aktualizacja and g_aktualizacja.wlaczona() and
        g_modules.getModule("updater"))
end

-- Runaria: katalog z init.lua, modules, mods i data w użyciu. Po aktualizacji to zweryfikowana kopia
-- w katalogu użytkownika (sprawdzana podpisem i SHA-256 przy każdym starcie), inaczej folder gry.
local KATALOG_KODU = g_resources.getWorkDir()
if g_aktualizacja and g_aktualizacja.katalogKodu() ~= "" then
    KATALOG_KODU = g_aktualizacja.katalogKodu()
end

-- setup logger: Runaria, plik logu ustawiany niżej, po utworzeniu katalogu użytkownika
g_logger.info("Operating system: " .. g_platform.getOSName())

-- print first terminal message
g_logger.info(g_app.getName() .. ' ' .. g_app.getVersion() .. ' rev ' .. g_app.getBuildRevision() .. ' (' ..
    g_app.getBuildCommit() .. ') built on ' .. g_app.getBuildDate() .. ' for arch ' ..
    g_app.getBuildArch())

-- setup lua debugger
if os.getenv("LOCAL_LUA_DEBUGGER_VSCODE") == "1" then
    require("lldebugger").start()
    g_logger.debug("Started LUA debugger.")
else
    g_logger.debug("LUA debugger not started (not launched with VSCode local-lua).")
end

-- add data directory to the search path
-- Runaria: najpierw data z folderu gry (tam jest grafika gry data/things), przed nią data z nakładki
if KATALOG_KODU ~= g_resources.getWorkDir() then
    g_resources.addSearchPath(g_resources.getWorkDir() .. 'data', true)
end
-- Runaria: zrozumiały komunikat dla gracza, który rozpakował archiwum tylko częściowo
local function brakFolderuGry(folder)
    g_logger.fatal(('Brakuje folderu "%s" obok Runaria.exe, gra jest rozpakowana niekompletnie.\n' ..
        'Usuń ten folder gry, rozpakuj całe archiwum ZIP ze strony runaria.pl ' ..
        '(prawy przycisk > Wyodrębnij wszystkie) i uruchom Runaria.exe z rozpakowanego folderu.\n\n' ..
        'The "%s" folder is missing next to Runaria.exe, the game was not fully extracted.\n' ..
        'Delete this game folder, extract the whole ZIP archive from runaria.pl ' ..
        '(right-click > Extract All) and run Runaria.exe from the extracted folder.'):format(folder, folder))
end

if not g_resources.addSearchPath(KATALOG_KODU .. 'data', true) then
    brakFolderuGry('data')
end

-- add modules directory to the search path
if not g_resources.addSearchPath(KATALOG_KODU .. 'modules', true) then
    brakFolderuGry('modules')
end

g_html.addGlobalStyle('/data/styles/html.css')
g_html.addGlobalStyle('/data/styles/custom.css')

-- try to add mods path too
g_resources.addSearchPath(KATALOG_KODU .. 'mods', true)

-- setup directory for saving configurations
g_resources.setupUserWriteDir(('%s/'):format(g_app.getCompactName()))

-- Runaria: log w katalogu użytkownika (katalog programu bywa tylko do odczytu: macOS, Program Files)
if g_resources.getWriteDir() ~= '' then
    g_logger.setLogFile(g_resources.getWriteDir():gsub('[/\\]+$', '') .. '/' .. g_app.getCompactName() .. '.log')
end

-- Runaria: bez paczek *.otpkg (szukane w każdym katalogu, także w katalogu użytkownika, i podpinane
-- przed sprawdzonymi plikami). Runaria ich nie używa, a byłyby kodem spoza autoaktualizacji.

-- load settings
g_configs.loadSettings('/config.otml')

g_modules.discoverModules()

-- libraries modules 0-99
g_modules.autoLoadModules(99)
g_modules.ensureModuleLoaded('corelib')
g_modules.ensureModuleLoaded('gamelib')
g_modules.ensureModuleLoaded('modulelib')
g_modules.ensureModuleLoaded("startup")

g_modules.autoLoadModules(999)
g_modules.ensureModuleLoaded('game_shaders') -- pre load

local function loadModules()
    -- client modules 100-499
    g_modules.autoLoadModules(499)
    g_modules.ensureModuleLoaded('client')

    -- game modules 500-999
    g_modules.autoLoadModules(999)
    g_modules.ensureModuleLoaded('game_interface')

    -- mods 1000-9999
    g_modules.autoLoadModules(9999)
    g_modules.ensureModuleLoaded('client_mods')

    -- Runaria: bez /runariarc.lua (mógłby leżeć w katalogu użytkownika, poza sprawdzanymi plikami)

    -- Runaria: start udany (moduły załadowane, okno działa) -> autoaktualizacja nie wycofa tej wersji
    if g_aktualizacja then
        scheduleEvent(function() g_aktualizacja.potwierdzStart() end, 5000)
    end

    -- uncomment the line below so that modules are reloaded when modified. (Note: Use only mod dev)
    -- g_modules.enableAutoReload()
end

-- run updater, must use data.zip
if g_app.hasUpdater() then
    g_modules.ensureModuleLoaded("updater")
    return Updater.init(loadModules)
end

loadModules()
