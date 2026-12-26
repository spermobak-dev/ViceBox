<div align="center">

# 🎮 VICEBOX — Игровая 3D ТВ Консоль для GTA VI

**Запускайте настоящие ПК-игры — включая *GTA: Vice City* и Unity DX11 проекты — прямо на 3D-телевизоре в доме Джейсона в GTA VI (VODKA, Vodka Continued, TEQUILA, LARP/LMB, Anachronic + VISE).**

[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-0078D6?style=for-the-badge)](https://github.com/)
[![Runtime](https://img.shields.io/badge/GTA%20VI-VODKA%20%7C%20Continued%20%7C%20TEQUILA%20%7C%20LARP%20%2B%20VISE-FF2A85?style=for-the-badge)](https://github.com/)
[![Graphics](https://img.shields.io/badge/Engines-DirectX%208%20%26%20DirectX%2011-16C8E8?style=for-the-badge)](https://github.com/)
[![License](https://img.shields.io/badge/License-MIT-22C55E?style=for-the-badge)](LICENSE)

**[English (README.md)](../README.md)** | **Русский**

</div>

---

## 🎬 Демонстрация работы

<div align="center">

[![ViceBox — GTA: Vice City на 3D-телевизоре Джейсона в GTA VI](demo.webp)](https://github.com/spermobak-dev/ViceBox/releases/download/v1.2.0/ViceBox-v1.2.0-demo.mp4)

*Реальный геймплей GTA: Vice City прямо на 3D-телевизоре в доме Джейсона в GTA VI — кликните по превью для полного видео 1080p60 со звуком.*  
▶ **[Полное видео 1080p60 — GitHub (`ViceBox-v1.2.0-demo.mp4`)](https://github.com/spermobak-dev/ViceBox/releases/download/v1.2.0/ViceBox-v1.2.0-demo.mp4)** | **[Зеркало — GTA HUB](https://git.gtahub.st/spermobak/ViceBox/releases/download/v1.2.0/ViceBox-v1.2.0-demo.mp4)**

</div>

---

## ✨ Возможности

- **Настоящая подмена экрана 3D-телевизора** — перехватывает `Bink2Scarlett.dll` в GTA VI (12/12 IAT-хуков, включая `BinkGoto`) и стримит картинку в YUV420p прямо на RenderTarget телевизора Джейсона (`0xA928F050`) с сохранением освещения, отражений и перспективы сцены. В v1.2.0 добавлены **single-slot Bink ping-pong** (вдвое меньше трафика RAM/GPU), **автокалибровка цветовой матрицы Bink2**, **MMCSS-буст потока RAGE Bink**, **SSE2 + streaming-store пайплайн** и **неблокирующий 3-слотовый D3D11/WGC staging**.
- **Интерактивный 3D ТВ Лаунчер** — при посадке за консоль прямо на экране телевизора открывается библиотека до **8 игр или приложений**, управляемая мышью, клавиатурой или геймпадом.
- **Поддержка разных движков и обычных приложений (DX8 x86 + DX11 / Unity x64 + WGC Window Capture)** —
  - `d3d8.dll` + `dinput8.dll` (32-bit) для классики DirectX 8 (например, **GTA: Vice City**) с нулевой задержкой staging, повышенным приоритетом CPU/GPU, мгновенным вводом клавиатуры/мыши и прямым пробросом геймпада DirectInput8.
  - `dxgi.dll` (64-bit) с неблокирующим 3-слотовым `D3D11_MAP_FLAG_DO_NOT_WAIT` staging, `SetGPUThreadPriority(7)` и синтетическим Win32 RawInput (`WM_INPUT`) для современных **DirectX 11 / Unity** игр.
  - **Режим WGC Window Capture** (Windows.Graphics.Capture D3D11 + SSE2 BGRA→RGBA с автоматическим откатом на `PrintWindow`, без прокси-DLL) для браузеров (Chrome, Edge, Brave, Firefox) и обычных программ Windows.
- **Полная поддержка геймпада и блокировка встроенных игр ТВ** — навигация по 3D-лаунчеру и меню `F12` с контроллера, комбинации (`LB+Start` полный экран, `LB+Y` выбор игры, `RB+Back` настройки, `LB+Back` стоп), прямой ввод DirectInput8/XInput и автоматическая блокировка стандартных мини-игр телевизора GTA VI (`R` / `B` по-прежнему позволяют встать).
- **100% прозрачность при обычном запуске** — прокси-DLL активируются только при запуске из-под консоли (`MOD4VC_EMBEDDED=1`); если запустить игру как обычно с рабочего стола, она работает полностью штатно.
- **Полноэкранный режим и нативный HUD в стиле GTA VI** — мгновенный переход на полный экран (`PgUp`) и подсказки в правом нижнем углу, стилизованные под интерфейс самой GTA VI (собрано под **VISE v1.0.1 / ABI 1.10**, включая внешний D3D11-оверлей HUD при DLSS Frame Generation).
- **Внутриигровое меню настроек и биндов (`F12`)** — живая телеметрия FPS/разрешения/геймпада, лимит FPS, опциональный стабилизатор FPS ТВ, яркость, пропорции 16:9 / 4:3, Zero-Decode Fast Path, переключение языка RU/EN на лету и переназначение всех клавиш мышью или геймпадом.
- **Обновлённый GUI-лаунчер (`ViceBoxLauncher.exe`)** —
  - Минималистичный тёмный интерфейс с однострочной навигацией, автопоиском раннера (**VODKA / Vodka Continued / TEQUILA / LARP (LMB) / Anachronic / Flamingo**) и корректным запуском `vodka-launcher.exe`.
  - **Встроенный автообновитель всего (GitHub + зеркало GTAHub + VISE)** — сам проверяет и обновляет **ViceBox** (лаунчер + `.asi` + все прокси-DLL) с GitHub с автоматическим переключением на зеркало **GTAHub (`git.gtahub.st`)**, а также обновляет/устанавливает **VISE** с проверкой SHA-256 в один клик.
  - Удобный менеджер `.exe` игр и браузеров (до 8 слотов) с автоматическим определением режима (DX8 / DX11 / Window Capture) и установкой прокси-DLL.
  - **Переключатель Вкл / Выкл мода в один клик** (перемещает `vc_console.asi` в `plugins/.disabled/` без потери ваших настроек и списка игр).
  - **Выбор языка (RU / EN)** — мгновенно меняет язык и в самом GUI-лаунчере, и на телевизоре/в HUD внутри GTA VI.

---

## 🚀 Быстрый старт (через GUI-лаунчер)

1. Убедитесь, что в вашей папке GTA VI установлены раннер (**VODKA**, **Vodka Continued**, **TEQUILA**, **LARP / LMB**, **Anachronic** и др.) и **VISE** (`vise_core.dll`).
2. Запустите **`ViceBoxLauncher.exe`** (из папки `build/` после сборки или из архива релиза).
3. Укажите путь к папке раннера (кнопка **Обзор...** или **Найти**).
4. Добавьте нужный `.exe` игры (например, `gta-vc.exe` или 64-битную Unity/DX11 игру) через **Выбрать .exe...** или вкладку **Игры на консоли**.
   - Лаунчер сам определит архитектуру `.exe` и установит нужные прокси-DLL рядом с игрой.
5. Выберите нужный язык (**RU** / **EN**) в шапке окна и нажмите **Установить / Применить настройки**.
6. Нажмите **Запустить GTA VI (VODKA)**, подойдите к консоли Джейсона и садитесь играть!

> **Как отключить мод?** Просто переведите тумблер **«Состояние мода»** в левой панели `ViceBoxLauncher.exe` в положение **ВЫКЛ** — мод аккуратно отключится, а оригинальная консоль GTA VI будет работать как обычно.

---

## ⌨️ Горячие клавиши в GTA VI (по умолчанию)

Все клавиши подобраны без конфликтов с VODKA и VISE, и их можно переназначить в **`ViceBoxLauncher.exe`** или прямо в игре через **`F12`**.

| Клавиша | Действие |
|---|---|
| `Home` | Открыть / закрыть меню выбора игр на 3D ТВ |
| `F12` | Открыть / закрыть графическое меню настроек мода |
| `PgDn` | Переключить режим 3D ТВ (Bink2) / 2D оверлей |
| `End` | Закрыть запущенную на консоли игру (или удерживать `LB + Back` на геймпаде) |
| `PgUp` | Открыть на полный экран / Выйти из полного экрана |
| `← / →` или `A / D` | Выбор карточки игры на телевизоре |
| `Enter` / `ЛКМ` / `(A)` | Запустить выбранную игру |
| `Esc` / `(B)` | Закрыть меню выбора игр |

---

## 🛠️ Сборка из исходников

### Что потребуется
- **Windows 10 / 11 (x64)**
- **[Zig](https://ziglang.org/)** (`winget install --exact --id zig.zig`) — собирает и 32-битные, и 64-битные C++ DLL/ASI одной командой.
- **VISE Developer SDK** — распакуйте в `./sdk/` (или укажите путь через `-ViseSdkInclude`).
- **[.NET 10 SDK](https://dotnet.microsoft.com/)** — для сборки GUI-лаунчера `ViceBoxLauncher.exe`.

### Команда сборки
```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

Готовые файлы появятся в папке `./build/`:
- `vc_console.asi` — 64-битный плагин VISE для GTA VI
- `d3d8.dll` и `dinput8.dll` — 32-битные прокси захвата и ввода для DirectX 8
- `dxgi.dll` — 64-битный прокси захвата и RawInput для DirectX 11 / Unity
- `ViceBoxLauncher.exe` — графический лаунчер и менеджер мода

---

## 🙏 Благодарности и использованные проекты

ViceBox построен на базе открытых SDK, исследований и слоёв совместимости сообщества моддеров GTA VI:

- **[VISE (VI Script Extender & Developer SDK)](https://github.com/letilav0/VISE)** от **[letilav0](https://github.com/letilav0)** — загрузчик плагинов (`vise_core.dll`), C++ SDK (`vise.hpp`, `vise_game.hpp`, `vise/game_ui.hpp`), DX12 HUD/оверлей, база нативов (`1.0.2.1`) и механизм отключения плагинов `.disabled`.
- **[ViceHook](https://github.com/0x000NULL/vicehook)** от **Ethan Aldrich ([0x000NULL](https://github.com/0x000NULL))** — исследования Story VM / нативов и опциональная поддержка `ViceHook.dll` (`blockGameInput`) для изоляции ввода.
- **[VODKA](https://git.gtahub.st/skuza/vodka)** от **[skuza](https://git.gtahub.st/skuza)** — основной слой совместимости Windows x64, на котором разрабатывался и тестировался ViceBox.
- **[Vodka Continued](https://git.gtahub.st/ClemEsBot1/vodka-continued)** от **[ClemEsBot1](https://git.gtahub.st/ClemEsBot1)** — форк-продолжение VODKA от сообщества.
- **[TEQUILA](https://git.gtahub.st/github/recompdev--tequila)** от **recompdev** — альтернативный раннер GTA VI.
- **[LARP More Better (LMB)](https://git.gtahub.st/larp-more-better/larp-more-better)** и сообщество **LARP** — базовая экосистема слоёв совместимости.
- **[Zig](https://github.com/ziglang/zig)** — тулчейн для кросс-компиляции 32-битных и 64-битных C++ прокси и плагинов.
- **[.NET & WPF](https://github.com/dotnet/wpf)** — фреймворк графического лаунчера `ViceBoxLauncher.exe`.

---

## ⚠️ Отказ от ответственности

Репозиторий содержит **исключительно открытый исходный код мода и лаунчера**. Никаких файлов игр, ассетов, чужих бинарников или SDK в репозитории нет.
