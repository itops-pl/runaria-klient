-- Runaria: autoaktualizacja przy starcie (zastępuje upstreamowy updater).
-- Manifest i podpis pobiera Lua, ale wszystko, co ważne, robi C++ (g_aktualizacja):
-- sprawdza podpis kluczem wkompilowanym w program, ochronę przed cofnięciem wersji,
-- buduje adresy plików (tylko https://runaria.pl/klient/aktualizacja/), sprawdza SHA-256
-- każdego pliku i atomowo przełącza wersję. Opis: docs/runaria-aktualizacje.md.
-- Błąd sieci albo serwera nigdy nie blokuje gry: klient startuje z tym, co ma.

Updater = {}

local PROBY = 3
local MAKS_MANIFEST = 8 * 1024 * 1024
local MAKS_PODPIS = 64 * 1024
local LIMIT_SPRAWDZANIA = 12000 -- ms na pobranie manifestu i podpisu
local STRONA_POBIERANIA = 'https://runaria.pl/pobierz'
local STRONA_PACZEK = 'https://runaria.pl/klient/pobierz/paczki.json'

local okno
local dalej
local zdarzenie
local operacja
local zakonczono = false

local function polski()
  local l = g_settings.get('locale', 'false')
  return l == 'pl' or l == 'false' or l == ''
end

local function t(pl, en)
  return polski() and pl or en
end

local function log(tekst)
  g_logger.info('Runaria aktualizacja: ' .. tekst)
end

local function ustawStatus(tekst)
  if okno then
    okno.status:setText(tekst)
  end
end

local function limit(bajty)
  if g_http.setMaxResponseSize then
    g_http.setMaxResponseSize(bajty)
  end
end

local function zakoncz()
  if zakonczono then
    return
  end
  zakonczono = true
  limit(0)
  removeEvent(zdarzenie)
  zdarzenie = nil
  if operacja then
    HTTP.cancel(operacja)
    operacja = nil
  end
  if okno then
    okno:destroy()
    okno = nil
  end
  if dalej then
    local f = dalej
    dalej = nil
    f()
  end
end

local function pokazNowyApk(wersja)
  local box
  local pobierz = function()
    g_platform.openUrl(STRONA_POBIERANIA)
    if box then box:destroy() end
  end
  local pozniej = function()
    if box then box:destroy() end
  end
  box = displayGeneralBox(t('Nowa wersja gry', 'New version'),
    t('Jest nowa wersja Runarii (' .. wersja .. '). Pobierz ją ze strony runaria.pl/pobierz i zainstaluj.',
      'A new version of Runaria (' .. wersja .. ') is available. Download it from runaria.pl/pobierz and install it.'),
    { { text = t('Pobierz', 'Download'), callback = pobierz }, { text = t('Później', 'Later'), callback = pozniej } },
    pobierz, pozniej)
end

local function bladInstalacji(tekst, wymagaProgramu)
  log('błąd: ' .. tekst)
  if not okno then
    return zakoncz()
  end
  local box
  local ok = function()
    if box then box:destroy() end
    zakoncz()
  end
  local strona = function()
    g_platform.openUrl(STRONA_POBIERANIA)
    ok()
  end
  local wiadomosc = t('Nie udało się zaktualizować gry: ', 'The game could not be updated: ') .. tekst
  if wymagaProgramu then
    wiadomosc = wiadomosc .. '\n\n' .. t('Możesz pobrać nową wersję ze strony runaria.pl/pobierz.',
      'You can download the new version from runaria.pl/pobierz.')
    box = displayGeneralBox(t('Aktualizacja', 'Update'), wiadomosc,
      { { text = t('Otwórz stronę', 'Open website'), callback = strona }, { text = t('Graj', 'Play'), callback = ok } },
      ok, ok)
  else
    box = displayGeneralBox(t('Aktualizacja', 'Update'), wiadomosc, { { text = 'Ok', callback = ok } }, ok, ok)
  end
end

local function zainstaluj(plan)
  ustawStatus(t('Instalowanie aktualizacji...', 'Installing the update...'))
  okno.mainProgress:setPercent(100)
  -- chwila na odświeżenie okna przed kopiowaniem plików
  zdarzenie = scheduleEvent(function()
    local blad = g_aktualizacja.zainstaluj()
    if blad ~= '' then
      return bladInstalacji(blad, plan.status == 'binarka')
    end
    log('zainstalowano wersję ' .. tostring(plan.wersja) .. ', restart')
    ustawStatus(t('Uruchamianie nowej wersji...', 'Starting the new version...'))
    zdarzenie = scheduleEvent(function() g_app.restart() end, 300)
  end, 100)
end

local function pobierz(plan, indeks, proba, pobrane)
  if not okno then return end
  local obiekt = plan.obiekty[indeks]
  if not obiekt then
    return zainstaluj(plan)
  end
  local mb = math.max(1, math.floor(plan.bajty / 1048576 + 0.5))
  okno.downloadStatus:setText(t('Pobieranie: ', 'Downloading: ') .. indeks .. ' / ' .. #plan.obiekty ..
    ' (' .. mb .. ' MB)')
  okno.mainProgress:setPercent(plan.bajty > 0 and math.floor(100 * pobrane / plan.bajty) or 0)
  okno.downloadProgress:setPercent(0)

  limit(obiekt.rozmiar + 1024)
  operacja = HTTP.download(obiekt.url, obiekt.sha256, function(_, _, err)
    operacja = nil
    if not okno then return end
    local blad = err
    if not blad then
      blad = g_aktualizacja.zapisz(obiekt.sha256)
      if blad == '' then blad = nil end
    end
    if blad then
      if proba >= PROBY then
        return bladInstalacji(tostring(blad), false)
      end
      log('ponawiam ' .. obiekt.sha256 .. ': ' .. tostring(blad))
      zdarzenie = scheduleEvent(function() pobierz(plan, indeks, proba + 1, pobrane) end, 1000 * proba)
      return
    end
    limit(0)
    pobierz(plan, indeks + 1, 1, pobrane + obiekt.rozmiar)
  end, function(postep)
    if okno then okno.downloadProgress:setPercent(postep) end
  end)
end

local pobierzManifest

local function sprawdz(manifest, podpis, ponowienie)
  local ok, plan = pcall(json.decode, g_aktualizacja.plan(manifest, podpis))
  -- manifest i podpis podmieniane są na serwerze dwoma rename: przy trafieniu w tę chwilę spróbuj raz jeszcze
  if ok and type(plan) == 'table' and plan.status == 'blad' and not ponowienie and
      tostring(plan.blad):find('podpis', 1, true) then
    log('podpis nie pasuje, ponawiam')
    return scheduleEvent(function() pobierzManifest(true) end, 2000)
  end
  removeEvent(zdarzenie)
  zdarzenie = nil
  if not ok or type(plan) ~= 'table' then
    log('zła odpowiedź planu')
    return zakoncz()
  end
  if plan.status == 'pliki' or plan.status == 'binarka' then
    log('nowa wersja ' .. tostring(plan.wersja) .. ': ' .. #plan.obiekty .. ' plików, ' .. plan.bajty .. ' B')
    ustawStatus(t('Aktualizacja do wersji ', 'Updating to version ') .. tostring(plan.wersja))
    okno.downloadStatus:show()
    okno.downloadProgress:show()
    return pobierz(plan, 1, 1, 0)
  end
  if plan.status == 'apk' then
    log('w manifeście nowy APK: ' .. tostring(plan.wersja))
    -- komunikat tylko, gdy strona ma już ten APK (serwer publikuje wyłącznie APK ze stałym kluczem).
    -- Sprawdzane przed startem modułów: limit rozmiaru odpowiedzi jest globalny dla g_http.
    zdarzenie = scheduleEvent(zakoncz, 8000)
    limit(MAKS_PODPIS)
    operacja = HTTP.get(STRONA_PACZEK, function(dane, err)
      operacja = nil
      limit(0)
      if zakonczono then return end
      local pokaz = false
      if not err and type(dane) == 'string' then
        local ok, j = pcall(json.decode, dane)
        local apk = ok and type(j) == 'table' and type(j.pliki) == 'table' and j.pliki['Runaria-Android.apk']
        pokaz = type(apk) == 'table' and plan.apk_sha256 ~= '' and apk.sha256 == plan.apk_sha256
      end
      if not pokaz then log('nowy APK jeszcze nie jest na stronie') end
      zakoncz()
      if pokaz then scheduleEvent(function() pokazNowyApk(plan.wersja) end, 1500) end
    end)
    return
  end
  if plan.status == 'blad' then
    log('manifest odrzucony: ' .. tostring(plan.blad))
  end
  zakoncz()
end

function Updater.init(loadModulesFunc)
  dalej = loadModulesFunc
  zakonczono = false
  if not g_aktualizacja or not g_aktualizacja.wlaczona() then
    return zakoncz()
  end
  okno = g_ui.displayUI('updater')
  okno:show()
  okno:raise()
  ustawStatus(t('Sprawdzanie aktualizacji...', 'Checking for updates...'))

  zdarzenie = scheduleEvent(function()
    log('serwer nie odpowiada, start bez aktualizacji')
    zakoncz()
  end, LIMIT_SPRAWDZANIA)

  pobierzManifest(false)
end

pobierzManifest = function(ponowienie)
  if zakonczono then return end
  local adres = g_aktualizacja.adres()
  limit(MAKS_MANIFEST)
  operacja = HTTP.get(adres .. 'manifest.json', function(manifest, err)
    operacja = nil
    if zakonczono then return end
    if err or type(manifest) ~= 'string' or manifest == '' then
      log('brak manifestu: ' .. tostring(err))
      return zakoncz()
    end
    limit(MAKS_PODPIS)
    operacja = HTTP.get(adres .. 'manifest.sig', function(podpis, err2)
      operacja = nil
      limit(0)
      if zakonczono then return end
      if err2 or type(podpis) ~= 'string' or podpis == '' then
        log('brak podpisu: ' .. tostring(err2))
        return zakoncz()
      end
      sprawdz(manifest, podpis, ponowienie)
    end)
  end)
end

function Updater.terminate()
  dalej = nil
  zakoncz()
end

-- przycisk "Anuluj" w oknie: gra startuje bez aktualizacji (nic nie zostaje przełączone)
function Updater.abort()
  log('przerwane przez gracza')
  zakoncz()
end
