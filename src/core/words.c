// SPDX-License-Identifier: AGPL-3.0-or-later
#include "words.h"

#include <string.h>

int pa_russian;

static const char *const W[][2] = {
    /* over the picture */
    { "LINK LOST", "ПОТЕРЯ СВЯЗИ" }, { "DISARMED", "ДИЗАРМ" }, { "SPOT", "ТОЧКА" }, { "CRASH", "ПАДЕНИЕ" }, { "TEST", "ТЕСТ" },
    { "%d m", "%d м" }, { "%.1f km", "%.1f км" }, { "%s %s to the %s", "%s %s %s" }, { "%s: no GPS in the goggles yet", "%s: в очках пока нет GPS" },
    { "Walk 15 m straight on, or Set North", "Пройдите 15 м прямо или укажите север" }, { "Go outside and wait a minute", "Выйдите на улицу и подождите минуту" },
    { "Room Test: turn on in Betaflight's OSD", "Тест в комнате: включите в OSD Betaflight" }, { "Room Test  pitch %d  roll %d  heading %03d", "Тест в комнате  тангаж %d  крен %d  курс %03d" },
    { "%s %s, heading %03d from takeoff", "%s %s, курс %03d от взлёта" }, { "Search zone %s around it", "Зона поиска: %s вокруг" },
    { "N", "С" }, { "E", "В" }, { "S", "Ю" }, { "W", "З" },
    { "north", "к северу" }, { "north-east", "к северо-востоку" }, { "east", "к востоку" }, { "south-east", "к юго-востоку" },
    { "south", "к югу" }, { "south-west", "к юго-западу" }, { "west", "к западу" }, { "north-west", "к северо-западу" },
    /* the map */
    { "Crash", "Падение" }, { "Disarmed", "Дизарм" }, { "Spot", "Точка" }, { "Link lost", "Потеря связи" }, { "You", "Вы" }, { "You are here", "Вы здесь" },
    { "%.0f m", "%.0f м" }, { "%.*f km", "%.*f км" }, { "%s %s of you", "%s %s от вас" }, { "%sHeight %.0f m", "%sВысота %.0f м" },
    { "The goggles have no GPS yet", "В очках пока нет GPS" }, { "Up, down: zoom   Left, right: You, marks   OK: move", "Вверх, вниз: масштаб   Влево, вправо: вы, метки   OK: двигать" },
    { "Arrows: move   OK: zoom", "Стрелки: двигать   OK: масштаб" }, { "No map yet", "Карты пока нет" },
    { "Download it before the flight, then it works without internet", "Скачайте её до полёта, дальше она работает без интернета" },
    { "The map file is broken", "Файл карты повреждён" }, { "Download it again", "Скачайте её ещё раз" },
    { "%.1f MB, from %s", "%.1f МБ, скачана %s" }, { "Map %u km, terrain %u km, kept until %s", "Карта %u км, рельеф %u км, хранится до %s" },
    { "deleted", "удаления" }, { "the goggles are switched off", "выключения очков" },
    /* the settings window */
    { "Features", "Функции" }, { "Appearance", "Вид" }, { "Camera", "Камера" }, { "Map", "Карта" }, { "Marks", "Метки" }, { "Presets", "Наборы" },
    { "Crash Marker", "Метка падения" }, { "Where it fell or the link was lost", "Где дрон упал или пропала связь" },
    { "Sky Trail", "След в небе" }, { "Sky Trail (beta)", "След в небе (бета)" }, { "Beta: a line where the drone has flown", "Бета: линия там, где летел дрон" },
    { "Trail Length", "Длина следа" }, { "How long the line stays", "Сколько времени видна линия" },
    { "Crash Marker Color", "Цвет метки падения" }, { "Sky Trail Color", "Цвет следа" }, { "Opacity", "Непрозрачность" }, { "Of everything Pilot Assist draws", "Всего, что рисует мод" },
    { "Center Dim", "Затемнение в центре" }, { "Dims the trail mid-screen", "Гасит след в центре" }, { "Size", "Размер" }, { "Lines and text", "Линий и текста" },
    { "Text Position", "Место текста" }, { "Of the text when there is no video", "Где стоит текст, когда нет видео" },
    { "Camera Angle", "Угол камеры" }, { "How far the drone's camera is tilted up", "Наклон вверх на дроне" }, { "Lens FOV", "Формат картинки" }, { "As in DJI's camera settings", "Как в настройках камеры DJI" },
    { "Room Test", "Тест в комнате" }, { "A level horizon to check with, no GPS needed", "Линия горизонта для проверки, GPS не нужен" },
    { "Set North", "Указать север" }, { "Look north, by a phone's compass, and press", "Посмотрите на север по компасу и нажмите" },
    { "Map Type", "Вид карты" }, { "Map Names", "Язык названий" }, { "Map Radius", "Радиус карты" }, { "Terrain Radius", "Радиус рельефа" }, { "Keep Map", "Хранить карту" },
    { "For the next download", "Для следующей загрузки" }, { "Delete Map", "Удалить карту" }, { "No map on the goggles", "Карты в очках нет" },
    { "On", "Вкл" }, { "Off", "Выкл" }, { "Shown", "Видна" }, { "Hidden", "Скрыта" }, { "km", "км" }, { "deg", "°" },
    { "30 s", "30 с" }, { "1 min", "1 мин" }, { "2 min", "2 мин" }, { "5 min", "5 мин" },
    { "Cyan", "Голубой" }, { "Green", "Зелёный" }, { "Yellow", "Жёлтый" }, { "Orange", "Оранжевый" }, { "Red", "Красный" }, { "Magenta", "Розовый" }, { "White", "Белый" },
    { "Small", "Мелкий" }, { "Medium", "Средний" }, { "Large", "Крупный" }, { "Top Left", "Слева вверху" }, { "Top Right", "Справа вверху" }, { "Bottom Left", "Слева внизу" }, { "Bottom Right", "Справа внизу" },
    { "Streets", "Улицы" }, { "Terrain", "Рельеф" }, { "Auto", "Авто" }, { "Local", "Местный" }, { "English", "Английский" }, { "Russian", "Русский" },
    { "10 km", "10 км" }, { "20 km", "20 км" }, { "40 km", "40 км" }, { "Until Restart", "До перезапуска" }, { "Until Deleted", "До удаления" },
    { "time unknown", "время неизвестно" }, { "Disarmed in flight", "Дизарм в полёте" }, { "zone %.0f m", "зона %.0f м" },
    { "Mark This Spot", "Отметить это место" }, { "Where you stand, by the goggles' GPS", "Где вы стоите, по GPS очков" },
    { "Minimal", "Минимум" }, { "Crash Marker only, small", "Только метка падения, мелко" }, { "Standard", "Стандарт" }, { "Crash Marker and Sky Trail", "Метка падения и след" },
    { "Full", "Всё" }, { "Everything, large and bright", "Все функции, крупно и ярко" }, { "Reset to Default", "Сбросить настройки" }, { "All settings; the markers stay", "Метки падений останутся" },
    { "Saved", "Сохранено" }, { "Not saved", "Не сохранено" }, { "No head sensor now", "Нет датчика головы" }, { "North is set", "Север указан" }, { "No GPS in the goggles yet", "Пока нет GPS" },
    { "Marked", "Отмечено" }, { "Deleted", "Удалено" }, { "Not deleted", "Не удалено" }, { "Preset is on", "Набор включён" }, { "Reset", "Сбросить" }, { "Done", "Готово" }, { "Cancel", "Отмена" }, { "Delete", "Удалить" }, { "Keep", "Оставить" },
    { "Delete this marker?", "Удалить эту метку?" }, { "It cannot be brought back.", "Вернуть её будет нельзя." },
    { "Delete the map?", "Удалить карту?" }, { "It can be downloaded again. The crash markers stay.", "Её можно скачать снова. Метки падений останутся." },
    { "Reset to Default?", "Сбросить настройки?" }, { "All settings of Pilot Assist go back. The crash markers stay.", "Все настройки мода вернутся к начальным. Метки падений останутся." },
    /* 0.3.0: the menu by features, the antenna, the download */
    { "Trail", "След" },
    { "Antenna", "Антенна" },
    { "Display", "Экран" },
    { "Offline Map", "Карта без интернета" },
    { "Saved Markers", "Сохранённые метки" },
    { "Show, hide, delete", "Показать, скрыть, удалить" },
    { "No markers yet", "Меток пока нет" },
    { "Show", "Показывать" },
    { "Color", "Цвет" },
    { "Antenna Guide", "Подсказка антенны" },
    { "Antenna Guide Color", "Цвет подсказки" },
    { "Weak Signal", "Слабый сигнал" },
    { "Antenna Test", "Тест антенны" },
    { "%s: within %d m, look around", "%s: ближе %d м, ищите вокруг" },
    { "Where to turn the head when the signal is weak", "Куда повернуть голову при слабом сигнале" },
    { "The hint comes below this", "Ниже этого появится подсказка" },
    { "The hint comes always, readings are saved", "Подсказка всегда, замеры пишутся в файл" },
    { "Your place and the drone's, for this mod", "Место вас и дрона для этого мода" },
    { "Off: no coordinates are read, shown or saved.", "Выкл: мод не читает и не хранит координаты." },
    { "The drone's own GPS goes on working.", "Сам GPS на дроне продолжает работать." },
    { "GPS is off", "GPS выключен" },
    { "Open Map", "Открыть карту" },
    { "The map around you", "Карта вокруг вас" },
    { "Download Map", "Загрузить карту" },
    { "Over your phone's Wi-Fi", "Через Wi-Fi телефона" },
    { "Phone's Wi-Fi", "Wi-Fi телефона" },
    { "not set", "не задан" },
    { "Download", "Скачать" },
    { "Shows the size first", "Сначала покажет размер" },
    { "Heights around you", "Высоты вокруг вас" },
    { "Streets and names around you", "Улицы и названия вокруг вас" },
    { "Where the goggles keep it", "Сколько хранить в очках" },
    { "All but the trail, medium", "Всё, кроме следа, среднее" },
    { "Joining your phone's Wi-Fi", "Подключаюсь к телефону" },
    { "Keep the hotspot page open on the phone", "Не закрывайте на телефоне страницу раздачи" },
    { "Cancelling", "Отменяю" },
    { "Asking how large it is", "Узнаю размер" },
    { "Nothing is downloaded yet", "Пока ничего не качается" },
    { "Downloading the map", "Качаю карту" },
    { "%.1f MB", "%.1f МБ" },
    { "%s of your phone's internet will be used.", "Уйдёт %s интернета с телефона." },
    { "Download the map?", "Скачать карту?" },
    { "BACK: cancel", "Назад: отмена" },
    { "Map is ready", "Карта готова" },
    { "Cancelled", "Отменено" },
    { "Try again", "Ещё раз" },
    { "Close", "Закрыть" },
    { "The Network mod is missing", "Нет мода Network" },
    { "Install Network in the tinkerglass app, then try again.", "Установите Network в приложении tinkerglass и попробуйте снова." },
    { "The phone's Wi-Fi is not set", "Не задан Wi-Fi телефона" },
    { "The goggles' own Wi-Fi is on", "Включён Wi-Fi самих очков" },
    { "Switch it off in DJI's menu, then try again.", "Выключите его в меню DJI и попробуйте снова." },
    { "The Wi-Fi is in use", "Wi-Fi уже занят" },
    { "Switch Network off in tinkerglass, Mods, then try again.", "Выключите Network в tinkerglass, Mods, и попробуйте снова." },
    { "The Wi-Fi did not start", "Wi-Fi не запустился" },
    { "Try again. If it stays so, restart the goggles.", "Попробуйте ещё раз. Не поможет: перезапустите очки." },
    { "No internet over the phone", "Нет интернета с телефона" },
    { "Joined, but nothing comes through. Is mobile data on?", "Подключение есть, а данных нет. Включён ли мобильный интернет?" },
    { "The internet broke off", "Интернет прервался" },
    { "Keep the phone near and try again. The old map is still there.", "Держите телефон рядом и попробуйте снова. Старая карта на месте." },
    { "The map server is not trusted", "Сервер карты не прошёл проверку" },
    { "Check the date on the goggles, then try again.", "Проверьте дату на очках и попробуйте снова." },
    { "The area is too large", "Слишком большая область" },
    { "Choose a smaller radius: 50 MB is the most.", "Уменьшите радиус: можно не больше 50 МБ." },
    { "The map could not be saved", "Карта не сохранилась" },
    { "Is there room on the goggles? The old map is still there.", "Есть ли место в очках? Старая карта на месте." },
    { "Not enough memory", "Не хватает памяти" },
    { "Choose a smaller radius.", "Уменьшите радиус." },
    /* 0.3.1: Wi-Fi on the goggles */
    { "Password: %s", "Пароль: %s" },
    { "Space", "Пробел" },
    { "Erase", "Стереть" },
    { "Ready", "Готово" },
    { "Arrows: move   OK: type   BACK: leave", "Стрелки: выбрать   OK: ввести   Назад: выйти" },
    { "Leave without the password?", "Выйти без пароля?" },
    { "What you typed will be lost.", "Введённое пропадёт." },
    { "Leave", "Выйти" },
    { "Go on typing", "Вводить дальше" },
    { "A Wi-Fi password has 8 characters or more", "В пароле Wi-Fi не меньше 8 знаков" },
    { "A Wi-Fi password has 63 characters at most", "В пароле Wi-Fi не больше 63 знаков" },
    { "Choose it above, in Phone's Wi-Fi.", "Выберите его строкой выше: Wi-Fi телефона." },
    { "The phone did not let us in", "Телефон не пустил" },
    { "Wrong password, or the hotspot is off. iPhone: also Maximize Compatibility.", "Пароль неверный или раздача выключена. На iPhone нужна Максимальная совместимость." },
    { "Looking for networks", "Ищу сети" },
    { "Switch the hotspot on the phone on and keep its page open", "Включите раздачу на телефоне и не закрывайте её страницу" },
    { "Joined, the internet is there", "Подключено" },
    { "Keep it", "Оставить" },
    { "Choose the network, type the password", "Выбрать сеть, ввести пароль" },
    { "This kind is not supported", "Такой тип не поддерживается" },
    { "Not supported", "Не поддерживается" },
    { "Chosen", "Выбрана" },
    { "Strong signal", "Сильный сигнал" },
    { "Medium signal", "Средний сигнал" },
    { "Weak signal", "Слабый сигнал" },
    { "No networks found", "Сетей не найдено" },
    { "Look again", "Искать ещё раз" },
    { "Is the hotspot's page open on the phone?", "Открыта ли на телефоне страница раздачи?" },
    { "Forget the network", "Забыть сеть" },
    { "Its name and password go from the goggles", "Имя и пароль сотрутся из очков" },
    { "Forgotten", "Забыто" },
};

const char *pa_t(const char *e) {
    if (pa_russian) for (size_t i = 0; i < sizeof W / sizeof *W; i++) if (!strcmp(W[i][0], e)) return W[i][1];
    return e;
}

/* ---- SQLite's file: pages; a table's rows are in leaf pages (13), a row is a header of types and then the values ---- */

static int number(const uint8_t *p, const uint8_t *end, uint64_t *v) {
    *v = 0;
    for (int i = 0; i < 9 && p + i < end; i++) {
        *v = *v << 7 | (p[i] & 127);
        if (!(p[i] & 128)) return i + 1;
    }
    return 0;
}

int pa_dji_language(const uint8_t *db, size_t n) {
    static const char key[] = "language";
    if (n < 512 || memcmp(db, "SQLite format 3", 16)) return -1;
    size_t page = (size_t)(db[16] << 8 | db[17]);
    if (page == 1) page = 65536;
    if (page < 512) return -1;
    for (size_t at = 0; at + page <= n; at += page) {
        const uint8_t *p = db + at, *h = at ? p : p + 100, *end = p + page;
        if (h[0] != 13) continue;
        const int cells = h[3] << 8 | h[4];
        for (int i = 0; i < cells && h + 8 + i * 2 + 2 <= end; i++) {
            const uint8_t *c = p + (h[8 + i * 2] << 8 | h[9 + i * 2]);
            uint64_t v, size, name, type;
            int k;
            if (c >= end || !(k = number(c, end, &v))) continue;
            c += k;
            if (!(k = number(c, end, &v))) continue;
            c += k;
            const uint8_t *q = c;
            if (!(k = number(q, end, &size))) continue;
            q += k;
            if (!(k = number(q, end, &name))) continue;
            q += k;
            if (!(k = number(q, end, &type))) continue;
            if ((size_t)(q + k - c) != size || name != 13 + 2 * (sizeof key - 1) || (size_t)(end - q - k) < sizeof key - 1 + 1 || memcmp(q + k, key, sizeof key - 1)) continue;
            if (type == 8 || type == 9) return (int)type - 8;
            if (type == 1) return (int8_t)q[k + (int)sizeof key - 1];
        }
    }
    return -1;
}
