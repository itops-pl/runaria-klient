-- Runaria: raport awarii klienta. Crash handler (src/framework/platform/*crashhandler.cpp) dopisuje raport do
-- raport-awarii.log w katalogu zapisu użytkownika. Przy następnym starcie pytamy gracza, czy go wysłać.
-- Wysyłamy tylko na zgodę, tylko treść raportu (wersja, system, stos wywołań), bez ścieżek z nazwą konta
-- systemu, bez logów i danych konta. Po decyzji (wyślij albo nie) plik jest usuwany, więc pytanie pada raz.
-- Odbiór: strona /api/runaria/awaria-klienta (repo serwera), opis w polityce prywatności.

local PLIK = '/raport-awarii.log'
local ADRES = 'https://runaria.pl/api/runaria/awaria-klienta'
local KLUCZ_ODRZUCONE = 'raportAwarii.obsluzony' -- skrót obsłużonej treści, gdyby usunięcie pliku się nie udało
local MAKS_RAPORT = 60000
local MAKS_RAPORTOW = 3

local okno
local zdarzenie

local function skrot(tekst)
  if g_crypt and g_crypt.sha256 then
    return g_crypt.sha256(tekst)
  end
  return tostring(#tekst)
end

-- usuwa ścieżki z nazwą konta (C:\Users\jan\..., /Users/jan/..., /home/jan/...) i znaki spoza ASCII
local function oczysc(tekst)
  tekst = tekst:gsub('%a:\\[^\n%(%[]*\\([^\\\n%(%[]+)', '%1')
  tekst = tekst:gsub('/Users/[^/\n]+/', '~/')
  tekst = tekst:gsub('/home/[^/\n]+/', '~/')
  tekst = tekst:gsub('[^\n\t\32-\126]', '?')
  return tekst
end

-- najwyżej MAKS_RAPORTOW ostatnich raportów z pliku (każdy zaczyna się od "== application crashed")
local function ostatnieRaporty(tresc)
  local raporty = {}
  local start = 1
  while true do
    local poczatek = tresc:find('== application crashed', start, true)
    if not poczatek then
      break
    end
    local nastepny = tresc:find('== application crashed', poczatek + 1, true)
    raporty[#raporty + 1] = tresc:sub(poczatek, nastepny and (nastepny - 1) or #tresc)
    if not nastepny then
      break
    end
    start = nastepny
  end
  local wynik = {}
  for i = math.max(1, #raporty - MAKS_RAPORTOW + 1), #raporty do
    wynik[#wynik + 1] = raporty[i]
  end
  return table.concat(wynik):sub(1, MAKS_RAPORT)
end

local function zamknijOkno()
  if okno then
    okno:destroy()
    okno = nil
  end
end

local function zakoncz(tresc)
  zamknijOkno()
  g_settings.set(KLUCZ_ODRZUCONE, skrot(tresc))
  g_settings.save()
  pcall(function() g_resources.deleteFile(PLIK) end)
end

-- Plik usuwamy dopiero po przyjęciu raportu przez serwer. Gdy wysyłka się nie uda, gra zapyta znowu przy
-- następnym starcie (zgoda jest za każdym razem osobna).
local function wyslij(tresc)
  local raport = oczysc(ostatnieRaporty(tresc))
  zamknijOkno()
  if raport == '' or not HTTP or not HTTP.postJSON then
    return zakoncz(tresc)
  end
  local dane = {
    wersja = (tostring(g_app.getVersion() or ''):gsub('[^%w%.%+%- ]', '')):sub(1, 32),
    system = (tostring(g_platform.getOSName() or ''):gsub('[^%w%.%+%- ]', '')):sub(1, 32),
    raport = raport,
  }
  HTTP.postJSON(ADRES, dane, function(_, err)
    if err then
      g_logger.warning('Raport awarii nie został wysłany: ' .. tostring(err))
    else
      g_logger.info('Raport awarii wysłany.')
      zakoncz(tresc)
    end
  end)
end

local function sprawdz()
  zdarzenie = nil
  if okno or not g_resources.fileExists(PLIK) then
    return
  end
  local ok, tresc = pcall(g_resources.readFileContents, PLIK)
  if not ok or type(tresc) ~= 'string' or not tresc:find('== application crashed', 1, true) then
    return
  end
  if g_settings.getString(KLUCZ_ODRZUCONE) == skrot(tresc) then
    pcall(function() g_resources.deleteFile(PLIK) end)
    return
  end

  local function tak() wyslij(tresc) end
  local function nie() zakoncz(tresc) end
  okno = displayGeneralBox(tr('Runaria closed because of an error'),
    tr('Last time Runaria closed because of an error. Can we receive the crash report? It contains the game version, your system and the list of functions the game was running. No password, account or character data.'),
    {
      { text = tr('Send'), callback = tak },
      { text = tr('Do not send'), callback = nie },
      anchor = AnchorHorizontalCenter
    }, nil, nie) -- Enter nic nie wysyła: gracz mógł właśnie wpisywać hasło, zgoda tylko przyciskiem
end

function init()
  zdarzenie = scheduleEvent(sprawdz, 2500)
end

function terminate()
  if zdarzenie then
    removeEvent(zdarzenie)
    zdarzenie = nil
  end
  zamknijOkno()
end
