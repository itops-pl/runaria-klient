-- Runaria: małe okno z odnośnikami (Discord, poradniki, zasady, sklep). Tylko adresy runaria.pl:
-- klient i tak otwiera wyłącznie zaufane adresy (HTTP.isTrustedUrl), a /discord przekierowuje serwer WWW.
-- Okno działa jak game_skills: dostaje rodzica przy wejściu do gry (setupOnStart) albo przy pierwszym otwarciu.
runariaController = Controller:new()

local runariaWindow = nil
local runariaButton = nil

local BASE = 'https://runaria.pl'
local LINKI = {
    { id = 'discord', url = BASE .. '/discord', pl = 'Discord', en = 'Discord' },
    { id = 'start', url = BASE .. '/guides/quickstart', pl = 'Jak zacząć', en = 'Getting started' },
    { id = 'hunting', url = BASE .. '/guides/hunting', pl = 'Gdzie expić', en = 'Where to hunt' },
    { id = 'rules', url = BASE .. '/pages/rules', pl = 'Zasady gry', en = 'Game rules' },
    { id = 'shop', url = BASE .. '/shop', pl = 'Sklep', en = 'Shop' },
}

local function jezykPl()
    local ok, wynik = pcall(function()
        local locale = modules.client_locales and modules.client_locales.getCurrentLocale()
        return locale and locale.name == 'pl'
    end)
    return ok and wynik == true
end

local function otworz(url)
    if HTTP and HTTP.isTrustedUrl(url) then
        g_platform.openUrl(url)
    end
end

-- Języka nie da się zmienić w trakcie gry bez ponownego logowania, więc wystarczy ustawić teksty przy każdym wejściu do gry.
local function ustawTeksty()
    if not runariaWindow then
        return
    end
    local pl = jezykPl()
    for _, link in ipairs(LINKI) do
        local przycisk = runariaWindow:recursiveGetChildById(link.id)
        if przycisk then
            przycisk:setText(pl and link.pl or link.en)
            przycisk.onClick = function()
                otworz(link.url)
            end
        end
    end
end

local function przelacz()
    if not runariaWindow or not runariaButton then
        return
    end
    if runariaButton:isOn() then
        runariaWindow:close()
        runariaButton:setOn(false)
    else
        if not runariaWindow:getParent() then
            local panel = modules.game_interface.findContentPanelAvailable(runariaWindow,
                runariaWindow:getMinimumHeight())
            if not panel then
                return
            end
            panel:addChild(runariaWindow)
        end
        runariaWindow:open()
        runariaButton:setOn(true)
    end
end

function runariaController:onInit()
    runariaButton = modules.game_mainpanel.addToggleButton('runariaButton', 'Runaria',
        '/images/options/button_runaria', przelacz, false, 2)
    runariaButton:setOn(true)
    runariaWindow = g_ui.loadUI('runaria')
    runariaWindow.onClose = function()
        if runariaButton then
            runariaButton:setOn(false)
        end
    end
    runariaWindow.onOpen = function()
        if runariaButton then
            runariaButton:setOn(true)
        end
    end
    runariaWindow:setup()
end

function runariaController:onGameStart()
    if not runariaWindow then
        return
    end
    ustawTeksty()
    runariaWindow:setupOnStart()
    if runariaButton then
        runariaButton:setOn(runariaWindow:isVisible())
    end
end

function runariaController:onGameEnd()
    if runariaWindow then
        runariaWindow:setParent(nil, true)
    end
end

function runariaController:onTerminate()
    if runariaWindow then
        runariaWindow:destroy()
    end
    if runariaButton then
        runariaButton:destroy()
    end
    runariaWindow = nil
    runariaButton = nil
end
