-- Game Compendium: in-game news, guides and client information.

local BUNDLED_NEWS_FILE = "/game_compendium/compendium.json"
local CACHED_NEWS_FILE = "/compendium_cache.json"
local IMAGES_PATH = "/game_compendium/images/"
local MAX_NEWS_FILE_SIZE = 10 * 1024 * 1024

local OTC_CATEGORY = "OTC"
local OTC_REDEMPTION_TITLE = "OTC Redemption"
-- Runaria: bez strony pobieranej z GitHuba upstreamu (zdalna treść HTML mogła wykonać Lua u gracza)
local OTC_REDEMPTION_URL = nil

-- Display order and presentation of the known news categories.
local CATEGORIES = {
    -- Runaria: newsy serwera (z /api/login, type "news") jako pierwsza kategoria, nad wbudowanym poradnikiem
    { id = "RUNARIA", text = "Runaria", icon = "icon-news-major-updates" },
    { id = "MAJOR UPDATES", text = "Major Updates", icon = "icon-news-major-updates" },
    { id = "PLAYER GUIDE", text = "Player Guide", icon = "icon-news-player-guide" },
    { id = "CLIENT FEATURES", text = "Client Features", icon = "icon-news-client-features" },
    { id = "USEFUL INFO", text = "Useful Info", icon = "icon-news-useful-info" },
    { id = "SUPPORT", text = "Support", icon = "icon-news-support" }
}
local DEFAULT_CATEGORY_ICON = "icon-news-player-guide"
local CATEGORY_BUTTON_HEIGHT = 36
local CATEGORY_BUTTON_SPACING = 1 -- must match the #categoryPanel layout spacing

compendiumController = Controller:new()

local compendiumButton = nil
local treeView = nil
local categoryRadioGroup = nil
local newsData = nil
-- Runaria: ostatnia odpowiedź serwera z newsami (świeża albo z pamięci podręcznej), osobno od poradnika z paczki
local remoteNews = nil
local RUNARIA_CATEGORY = "RUNARIA"
local MAX_REMOTE_ENTRIES = 30
local needsRebuild = true
local newsRequestId = nil
local otcRequestId = nil
local otcPageCache = nil
local contentToken = 0
local contentLinks = {}

-- /*=============================================
-- =            Helpers                  =
-- =============================================*/

local function isUiAlive()
    local ui = compendiumController.ui
    return ui ~= nil and not ui:isDestroyed()
end

local function cancelRequest(operationId)
    if operationId then
        HTTP.cancel(operationId)
    end
    return nil
end

local function normalizeCategory(category)
    if type(category) ~= "string" or category == "" then
        return nil
    end
    return category:upper()
end

local function getCategoryInfo(categoryId)
    for _, info in ipairs(CATEGORIES) do
        if info.id == categoryId then
            return info
        end
    end

    local text = categoryId:lower():gsub("(%a)(%w*)", function(first, rest)
        return first:upper() .. rest
    end)
    return { id = categoryId, text = text, icon = DEFAULT_CATEGORY_ICON }
end

-- The HTML engine evaluates "on*" handlers and "*" bindings as Lua code, so tags are
-- rebuilt keeping only presentational attributes.
local ALLOWED_HTML_ATTRIBUTES = {
    style = true, width = true, height = true, src = true, alt = true, href = true,
    align = true, valign = true, border = true, cellpadding = true, cellspacing = true,
    colspan = true, rowspan = true, vspace = true, hspace = true, title = true, bgcolor = true
}

-- Runaria: biała lista znaczników. Wszystko inne (script, style, link, html, nieznane) nie wychodzi jako znacznik.
local ALLOWED_HTML_TAGS = {
    p = true, br = true, hr = true, b = true, strong = true, i = true, em = true, u = true, s = true,
    span = true, div = true, center = true, font = true, small = true, big = true, sub = true, sup = true,
    h1 = true, h2 = true, h3 = true, h4 = true, h5 = true, h6 = true, blockquote = true, pre = true, code = true,
    table = true, thead = true, tbody = true, tfoot = true, tr = true, td = true, th = true,
    ul = true, ol = true, li = true, a = true, img = true
}

local function stripUnsafeAttributes(tag)
    local tagName, pos = tag:match("^<([%w]+)()")
    if not tagName then
        return ""
    end

    local parts = { "<", tagName }
    local tagEnd = #tag - 1
    while pos <= tagEnd do
        local nextPos = tag:match("^[%s/]+()", pos)
        if nextPos then
            pos = nextPos
        else
            local name, afterName = tag:match("^([^%s=/>\"'`<]+)()", pos)
            if not name then
                pos = pos + 1
            else
                pos = afterName
                local value
                local eqPos = tag:match("^%s*=%s*()", pos)
                if eqPos then
                    local quote = tag:sub(eqPos, eqPos)
                    if quote == '"' or quote == "'" then
                        local closing = tag:find(quote, eqPos + 1, true)
                        if not closing or closing > tagEnd then
                            closing = tagEnd + 1
                        end
                        value = tag:sub(eqPos + 1, closing - 1)
                        pos = closing + 1
                    else
                        local raw, afterValue = tag:match("^([^%s>\"'`<]*)()", eqPos)
                        value = raw
                        pos = afterValue
                    end
                end

                if ALLOWED_HTML_ATTRIBUTES[name:lower()] then
                    if value then
                        parts[#parts + 1] = string.format(' %s="%s"', name, (value:gsub('"', "&quot;")))
                    else
                        parts[#parts + 1] = " " .. name
                    end
                end
            end
        end
    end

    if tag:match("/%s*>$") then
        parts[#parts + 1] = " /"
    end
    parts[#parts + 1] = ">"
    return table.concat(parts)
end

-- Runaria: jedno przejście po wszystkich "<". Zostaje tylko kompletny znacznik z białej listy, odbudowany przez
-- stripUnsafeAttributes; każdy inny "<" staje się tekstem (&lt;). Poprzedni filtr dało się obejść sklejonym
-- "<scr<script></script>ipt>" (usuwanie par było jednoprzebiegowe) i znacznikiem bez ">" na końcu treści,
-- którego atrybuty (*text, on*) silnik HTML i tak wykonywał jako Lua.
local function neutralizeTags(text)
    local out, pos = {}, 1
    while true do
        local lt = text:find("<", pos, true)
        if not lt then
            out[#out + 1] = text:sub(pos)
            break
        end
        out[#out + 1] = text:sub(pos, lt - 1)

        local closeName, closeEnd = text:match("^</(%a[%w]*)%s*>()", lt)
        local openTag, openEnd = text:match("^(<%a[^<>]*>)()", lt)
        if closeName and ALLOWED_HTML_TAGS[closeName:lower()] then
            out[#out + 1] = "</" .. closeName .. ">"
            pos = closeEnd
        elseif openTag and ALLOWED_HTML_TAGS[openTag:match("^<(%w+)"):lower()] then
            out[#out + 1] = stripUnsafeAttributes(openTag)
            pos = openEnd
        else
            out[#out + 1] = "&lt;"
            pos = lt + 1
        end
    end
    return table.concat(out)
end

-- Remote/bundled content is untrusted: drop scripts, styles and Lua-evaluated attributes.
-- Valid http(s) links are stored in `links` and the anchor only receives their index.
local function sanitizeHtml(text, links)
    if type(text) ~= "string" then
        return ""
    end

    text = text:gsub("<!%-%-.-%-%->", "")
    -- Runaria: do skutku, bo usunięcie jednej pary mogło skleić następną; resztki i tak zatrzyma neutralizeTags
    local removed
    repeat
        local scripts, styles
        text, scripts = text:gsub("<[sS][cC][rR][iI][pP][tT].-</[sS][cC][rR][iI][pP][tT]%s*>", "")
        text, styles = text:gsub("<[sS][tT][yY][lL][eE].-</[sS][tT][yY][lL][eE]%s*>", "")
        removed = scripts + styles
    until removed == 0
    -- Relative/empty image sources would resolve against the module folder and fail to load.
    text = text:gsub("<[iI][mM][gG][^>]*>", function(tag)
        if tag:find("[sS][rR][cC]%s*=%s*[\"']?[hH][tT][tT][pP][sS]?://") then
            return tag
        end
        return ""
    end)
    text = neutralizeTags(text)
    text = text:gsub('<[aA](%s[^>]*)>', function(attrs)
        local href = attrs:match('%s[hH][rR][eE][fF]="([^"]*)"')
        attrs = attrs:gsub('%s[hH][rR][eE][fF]="[^"]*"', "")
        if links and href then
            href = href:gsub("&amp;", "&"):trim()
            if href:lower():match("^https?://[^%s\"'<>]+$") then
                links[#links + 1] = href
                return string.format('<a%s onclick="self:openContentLink(%d)">', attrs, #links)
            end
        end
        return "<a" .. attrs .. ">"
    end)
    -- The HTML engine does not draw list markers, so numbers/bullets are added as text.
    text = text:gsub("<[lL][iI]>", "<li>- ")
    text = text:gsub("<[lL][iI](%s[^>]*)>", "<li%1>- ")
    text = text:gsub("(<[oO][lL][^>]*>)(.-)(</[oO][lL]%s*>)", function(open, body, close)
        local index = 0
        body = body:gsub("<li([^>]*)>%- ", function(attrs)
            index = index + 1
            return string.format("<li%s>%d. ", attrs, index)
        end)
        return open .. body .. close
    end)
    -- Text between "{{" and "}}" is evaluated as Lua by the HTML engine.
    -- Runaria: wszystkie encje liczbowe są neutralizowane (dekoder C++ akceptuje formy, które omijały
    -- poprzedni filtr), a klamry z treści z zewnątrz zamieniane na nawiasy, więc "{{...}}" nie powstanie.
    text = text:gsub("&#", "&amp;#")
    text = text:gsub("{", "("):gsub("}", ")")
    return text
end

local function formatTimestamp(timestamp)
    timestamp = tonumber(timestamp)
    if not timestamp or timestamp <= 0 then
        return nil
    end
    return os.date("%Y-%m-%d %H:%M", timestamp)
end

local function getDataTimestamp(data)
    if type(data) ~= "table" then
        return 0
    end
    return math.max(tonumber(data.lastupdatetimestamp) or 0, tonumber(data.maxeditdate) or 0)
end

local function isValidNewsData(data)
    return type(data) == "table" and type(data.gamenews) == "table"
end

-- /*=============================================
-- =            Json                  =
-- =============================================*/

local function readNewsFile(path)
    if not g_resources.fileExists(path) then
        return nil
    end

    local status, result = pcall(function()
        return json.decode(g_resources.readFileContents(path))
    end)
    if not status then
        g_logger.error(string.format("[Compendium] Unable to read '%s': %s", path, tostring(result)))
        return nil
    end

    if not isValidNewsData(result) then
        g_logger.warning(string.format("[Compendium] Ignoring '%s': missing gamenews", path))
        return nil
    end
    return result
end

-- Runaria: newsy serwera nie zastępują poradnika z paczki, tylko stają nad nim w kategorii "Runaria".
-- Z odpowiedzi serwera bierzemy wyłącznie tytuł, treść i datę; kategorię, typ i id nadajemy sami, żeby zdalna
-- treść nie mogła podmienić ani pogrupować wpisów poradnika. Treść i tak przechodzi przez sanitizeHtml.
local function combineNews(bundled, remote)
    local entries = {}
    if isValidNewsData(remote) then
        for index, entry in ipairs(remote.gamenews) do
            if index > MAX_REMOTE_ENTRIES then
                break
            end
            if type(entry) == "table" and type(entry.headline) == "string" and type(entry.message) == "string" then
                entries[#entries + 1] = {
                    id = "runaria-" .. tostring(index),
                    headline = entry.headline,
                    message = entry.message,
                    publishdate = entry.publishdate,
                    category = RUNARIA_CATEGORY,
                    type = "REGULAR"
                }
            end
        end
    end
    if isValidNewsData(bundled) then
        for _, entry in ipairs(bundled.gamenews) do
            entries[#entries + 1] = entry
        end
    end
    return {
        gamenews = entries,
        lastupdatetimestamp = math.max(getDataTimestamp(bundled), getDataTimestamp(remote))
    }
end

-- Tytuły i treści jako jeden napis, do sprawdzenia, czy odpowiedź serwera różni się od tego, co już mamy.
local function newsFingerprint(data)
    if not isValidNewsData(data) then
        return ""
    end
    local parts = {}
    for index, entry in ipairs(data.gamenews) do
        if index > MAX_REMOTE_ENTRIES then
            break
        end
        if type(entry) == "table" then
            parts[#parts + 1] = tostring(entry.headline) .. "\0" .. tostring(entry.message)
        end
    end
    return table.concat(parts, "\1")
end

local function loadLocalNews()
    remoteNews = readNewsFile(CACHED_NEWS_FILE)
    return combineNews(readNewsFile(BUNDLED_NEWS_FILE), remoteNews)
end

local function saveNewsCache(data)
    local status, result = pcall(json.encode, data, 2)
    if not status then
        g_logger.error("[Compendium] Unable to encode news data: " .. tostring(result))
        return false
    end
    if result:len() > MAX_NEWS_FILE_SIZE then
        g_logger.error("[Compendium] News data is too large, cache not saved")
        return false
    end

    local saved, err = pcall(g_resources.writeFileContents, CACHED_NEWS_FILE, result)
    if not saved then
        g_logger.error("[Compendium] Unable to save news cache: " .. tostring(err))
        return false
    end
    return true
end

-- /*=============================================
-- =            Content                  =
-- =============================================*/

-- Rendering is deferred and coalesced so rapid entry switches only build the last selection,
-- and pending HTML layout tasks of the previous content are not destroyed mid-flush.
local function renderContent(token, title, message)
    if token ~= contentToken or not isUiAlive() then
        return
    end

    local contentPanel = compendiumController:findWidget("#contentPanel")
    if contentPanel then
        contentPanel:setTitle(title or "")
    end

    local contentArea = compendiumController:findWidget("#contentArea")
    if not contentArea then
        return
    end

    contentLinks = {}
    local html = sanitizeHtml(message, contentLinks)
    if html:trim() == "" then
        contentArea:destroyChildren()
    else
        contentArea:html(html)
    end

    if contentArea.verticalScrollBar then
        contentArea.verticalScrollBar:setValue(0)
    end
end

local function setContent(title, message)
    contentToken = contentToken + 1
    local token = contentToken
    addEvent(function()
        renderContent(token, title, message)
    end)
    return token
end

local function showOtcRedemption()
    if otcPageCache then
        setContent(OTC_REDEMPTION_TITLE, otcPageCache)
        return
    end

    local token = setContent(OTC_REDEMPTION_TITLE, "<p>Loading...</p>")
    otcRequestId = cancelRequest(otcRequestId)
    otcRequestId = HTTP.get(OTC_REDEMPTION_URL, function(data, err)
        otcRequestId = nil
        if err or type(data) ~= "string" or data == "" then
            g_logger.warning("[Compendium] Unable to load the OTC Redemption page: " .. tostring(err or "empty response"))
            if token == contentToken then
                setContent(OTC_REDEMPTION_TITLE,
                    "<p>Unable to load the OTC Redemption page. Please check your connection and try again.</p>")
            end
            return
        end

        otcPageCache = data
        if token == contentToken then
            setContent(OTC_REDEMPTION_TITLE, otcPageCache)
        end
    end)
end

-- /*=============================================
-- =            build treeView                  =
-- =============================================*/

-- The tree is not an HTML node, so the list does not notice when its height changes
-- (category filter, group expand/collapse) and the scroll range must be refreshed manually.
local function refreshEntryListScroll(resetToTop)
    local function refresh()
        if not isUiAlive() then
            return
        end

        local entryList = compendiumController:findWidget("#entryList")
        if not entryList or entryList:isDestroyed() then
            return
        end

        entryList:updateScrollBars()
        local scrollBar = entryList.verticalScrollBar
        if scrollBar and resetToTop then
            scrollBar:setValue(scrollBar:getMinimum())
        end
    end

    refresh()
    -- The tree relayouts (and resizes) after the filter/expand call returns.
    addEvent(refresh)
end

local function destroyCategoryButtons()
    if categoryRadioGroup then
        categoryRadioGroup.onSelectionChange = nil
        categoryRadioGroup:destroy()
        categoryRadioGroup = nil
    end

    local categoryPanel = compendiumController:findWidget("#categoryPanel")
    if categoryPanel then
        categoryPanel:destroyChildren()
    end
end

local function createCategoryButton(parent, id, text, icon)
    local button = g_ui.createWidget("ButtonTibia14", parent)
    button:setId((id:gsub("%s", "_")))
    button.categoryId = id
    button:setText(text)
    button:setHeight(CATEGORY_BUTTON_HEIGHT)
    button.icon:setImageSource(icon)
    button.icon:setImageSize("32 32")
    button.icon:setSize({ width = 32, height = 32 })
    -- Shift the centered label right of the 32px icon so long names are not covered.
    button:setTextOffset({ x = 18, y = 0 })
    return button
end

-- Spread the panel width over the buttons (remainder pixels go to the first ones) so the row
-- always ends exactly at the panel edge.
local function fitCategoryButtons()
    if not isUiAlive() then
        return
    end

    local categoryPanel = compendiumController:findWidget("#categoryPanel")
    if not categoryPanel or categoryPanel:isDestroyed() then
        return
    end

    local buttons = categoryPanel:getChildren()
    local count = #buttons
    if count == 0 then
        return
    end

    local available = categoryPanel:getPaddingRect().width - CATEGORY_BUTTON_SPACING * (count - 1)
    -- ButtonTibia14 uses negative margins, so neighbours overlap; the margins are part of the row width.
    for _, button in ipairs(buttons) do
        available = available - button:getMarginLeft() - button:getMarginRight()
    end
    if available <= 0 then
        return
    end

    local baseWidth = math.floor(available / count)
    local remainder = available - baseWidth * count
    for index, button in ipairs(buttons) do
        button:setWidth(baseWidth + (index <= remainder and 1 or 0))
    end
end

local function createCategoryButtons(presentCategories)
    destroyCategoryButtons()

    local categoryPanel = compendiumController:findWidget("#categoryPanel")
    if not categoryPanel then
        return
    end

    local ordered = {}
    for _, info in ipairs(CATEGORIES) do
        if presentCategories[info.id] then
            table.insert(ordered, info)
        end
    end

    local unknown = {}
    for categoryId in pairs(presentCategories) do
        local known = categoryId == OTC_CATEGORY
        for _, info in ipairs(CATEGORIES) do
            if info.id == categoryId then
                known = true
                break
            end
        end
        if not known then
            table.insert(unknown, getCategoryInfo(categoryId))
        end
    end
    table.sort(unknown, function(a, b)
        return a.id < b.id
    end)
    for _, info in ipairs(unknown) do
        table.insert(ordered, info)
    end

    categoryRadioGroup = UIRadioGroup.create()
    for _, info in ipairs(ordered) do
        local button = createCategoryButton(categoryPanel, info.id, info.text, IMAGES_PATH .. info.icon)
        categoryRadioGroup:addWidget(button)
    end

    local otcButton = createCategoryButton(categoryPanel, OTC_CATEGORY, OTC_CATEGORY, IMAGES_PATH .. "otcicon")
    otcButton.icon:setImageSize("16 16")
    categoryRadioGroup:addWidget(otcButton)
    fitCategoryButtons()

    categoryRadioGroup.onSelectionChange = function(_, selectedWidget)
        if selectedWidget and treeView then
            treeView:filterByFlag("category", selectedWidget.categoryId, true)
            refreshEntryListScroll(true)
        end
    end

    local defaultButton = categoryRadioGroup:getFirstWidget()
    if defaultButton then
        categoryRadioGroup:selectWidget(defaultButton)
    end
end

local function addOtcContent()
    if not OTC_REDEMPTION_URL then
        return
    end
    treeView:addCategory(OTC_REDEMPTION_TITLE, "/images/icons/icon_controls", showOtcRedemption, nil, {
        category = OTC_CATEGORY,
        type = "REGULAR",
        id = "otc-redemption"
    })
end

local function buildNewsUI()
    if not treeView or not isUiAlive() then
        return
    end

    treeView:clearCategories()
    setContent("", "")

    local data = newsData or { gamenews = {} }
    local headers = {}
    local presentCategories = {}

    local function createCallback(entry)
        return function()
            setContent(entry.headline, entry.message)
        end
    end

    -- Group headers first, since entries can reference headers declared later in the data.
    for _, entry in ipairs(data.gamenews) do
        if type(entry) == "table" and entry.id ~= nil and tostring(entry.type):upper() == "GROUP HEADER" then
            local category = normalizeCategory(entry.category)
            if category then
                presentCategories[category] = true
            end
            headers[entry.id] = treeView:addCategory(tostring(entry.headline or ""), "", createCallback(entry), nil, {
                category = category,
                type = "GROUP HEADER",
                id = entry.id
            })
        end
    end

    for _, entry in ipairs(data.gamenews) do
        local entryType = type(entry) == "table" and tostring(entry.type):upper() or nil
        if entryType == "REGULAR" or entryType == "RETURNER" then
            local parent = entry.groupheaderid ~= nil and headers[entry.groupheaderid] or nil
            local category = normalizeCategory(entry.category)
            if not category and parent then
                category = parent.flags.category
            end
            if category then
                presentCategories[category] = true
            end

            local flags = { category = category, type = entryType, id = entry.id }
            local headline = tostring(entry.headline or "")
            if parent then
                treeView:addSubCategory(parent, headline, "", createCallback(entry), nil, flags)
            else
                treeView:addCategory(headline, "", createCallback(entry), nil, flags)
            end
        end
    end

    addOtcContent()
    createCategoryButtons(presentCategories)

    local lastUpdateLabel = compendiumController:findWidget("#lastUpdateLabel")
    if lastUpdateLabel then
        local date = formatTimestamp(getDataTimestamp(data))
        lastUpdateLabel:setText(date and tr("Last update: %s", date) or "")
        lastUpdateLabel:setVisible(date ~= nil)
    end

    needsRebuild = false
end

-- /*=============================================
-- =            HTTP                  =
-- =============================================*/

local function requestRemoteNews()
    if newsRequestId or not Services or type(Services.status) ~= "string" or Services.status == "" then
        return
    end

    -- Runaria: tabela zamiast gotowego tekstu, żeby HTTP.post wysłał Content-Type application/json.
    -- Tekst szedł jako formularz i strona odrzucała go kodem 403 (ochrona przed formularzami z innych stron).
    newsRequestId = HTTP.post(Services.status, { type = "news" }, function(message, err)
        newsRequestId = nil
        if err then
            g_logger.warning("[Compendium] News request failed: " .. tostring(err))
            return
        end

        local jsonPart = type(message) == "string" and message:match("{.*}") or nil
        if not jsonPart then
            g_logger.warning("[Compendium] News response does not contain JSON")
            return
        end

        -- Runaria: pusta lista jest poprawną odpowiedzią (newsy wycofane), pusty obiekt to błąd po stronie serwera
        local status, remote = pcall(json.decode, jsonPart)
        if not status or not isValidNewsData(remote) then
            g_logger.warning("[Compendium] News response has an invalid format")
            return
        end

        -- Runaria: bez zmian w treści nie przebudowujemy okna, które gracz właśnie czyta
        if newsFingerprint(remote) == newsFingerprint(remoteNews) then
            return
        end

        saveNewsCache(remote)
        remoteNews = remote
        newsData = combineNews(readNewsFile(BUNDLED_NEWS_FILE), remoteNews)
        needsRebuild = true
        if isUiAlive() and compendiumController.ui:isVisible() then
            buildNewsUI()
        end
    end, false)
end

-- /*=============================================
-- =            Windows                  =
-- =============================================*/

function show()
    if not isUiAlive() then
        return
    end

    compendiumController.ui:show()
    compendiumController.ui:raise()
    compendiumController.ui:focus()
    if compendiumButton then
        compendiumButton:setOn(true)
    end

    if not newsData then
        newsData = loadLocalNews()
        needsRebuild = true
    end
    if needsRebuild then
        buildNewsUI()
    end
    requestRemoteNews()
end

function hide()
    if not isUiAlive() then
        return
    end

    compendiumController.ui:hide()
    if compendiumButton then
        compendiumButton:setOn(false)
    end
end

function toggle()
    if not isUiAlive() then
        return
    end

    if compendiumController.ui:isVisible() then
        hide()
    else
        show()
    end
end

function compendiumController:hide()
    hide()
end

-- /*=============================================
-- =            Controller                  =
-- =============================================*/

function compendiumController:openContentLink(index)
    local url = contentLinks[tonumber(index)]
    if url then
        g_platform.openUrl(url)
    end
end

function compendiumController:onInit()
    self:loadHtml("game_compendium.html")
    self.ui:hide()

    local entryList = self:findWidget("#entryList")
    treeView = UITreeView.create()
    treeView:setId("compendiumTreeView")
    treeView:setup(entryList, self:findWidget("#contentArea"))
    treeView:addAnchor(AnchorTop, "parent", AnchorTop)
    treeView:addAnchor(AnchorLeft, "parent", AnchorLeft)
    treeView:setAutoSelectFirstSubCategory(true)
    treeView:setCategorySpacing(8)
    treeView:setUseSubCategoryIndentation(true)
    treeView:setMargin(15)

    -- The tree is not an HTML node, so keep its width in sync with the list (minus its scrollbar).
    local function fitTreeToList()
        if not treeView or treeView:isDestroyed() or entryList:isDestroyed() then
            return
        end
        local scrollBar = entryList.verticalScrollBar
        local scrollBarWidth = scrollBar and scrollBar:getWidth() or 0
        local width = entryList:getPaddingRect().width - scrollBarWidth
        if width > 0 then
            treeView:setWidth(width)
        end
    end
    self:registerUIEvents(entryList, {
        onGeometryChange = fitTreeToList
    })
    self:registerUIEvents(treeView, {
        onGeometryChange = function()
            refreshEntryListScroll(false)
        end
    })
    self:registerUIEvents(self:findWidget("#categoryPanel"), {
        onGeometryChange = fitCategoryButtons
    })
    fitTreeToList()
end

function compendiumController:onTerminate()
    contentToken = contentToken + 1
    contentLinks = {}
    newsRequestId = cancelRequest(newsRequestId)
    otcRequestId = cancelRequest(otcRequestId)
    destroyCategoryButtons()

    if treeView then
        if not treeView:isDestroyed() then
            treeView:clearCategories()
            treeView:destroy()
        end
        treeView = nil
    end

    if compendiumButton then
        compendiumButton:destroy()
        compendiumButton = nil
    end

    newsData = nil
    remoteNews = nil
    otcPageCache = nil
    needsRebuild = true
end

function compendiumController:onGameStart()
    if g_game.getClientVersion() < 1100 then
        return
    end

    if not compendiumButton then
        compendiumButton = modules.game_mainpanel.addToggleButton("compendiumButton", tr("Compendium"),
            IMAGES_PATH .. "button_compendium", toggle, false, 22)
        -- button_compendium is a vertical sprite: normal state at y 0-20, active state at y 20-40.
        if compendiumButton then
            compendiumButton:mergeStyle({
                ["$pressed"] = { ["image-clip"] = "0 20 20 20" },
                ["$on"] = { ["image-clip"] = "0 20 20 20" }
            })
        end
    end
end

function compendiumController:onGameEnd()
    hide()
    otcRequestId = cancelRequest(otcRequestId)
end
