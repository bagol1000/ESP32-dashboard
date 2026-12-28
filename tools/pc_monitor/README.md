# Finboard PC Monitor — Agent dla Windows

Lekki program działający w tle na komputerze z Windows, który co **1 sekundę** odczytuje parametry sprzętu (CPU, GPU, RAM, ruch sieciowy i ping) i wysyła je na płytkę Finboard pod adres `POST http://<adres_plytki>/api/v1/pc`.

Gdy komputer jest wyłączony lub agent nie wysyła danych przez **5 sekund**, ekran na płytce wyświetla **`PC OFFLINE`**, a włączony **Smart Skip** automatycznie pomija ten ekran w rotacji.

---

## 1. Wymagania i szybki test

1. Zainstalowany **Python 3.10+** oraz biblioteka `psutil`:
   ```powershell
   pip install -r requirements.txt
   ```
2. Skopiuj `config.example.json` jako `config.json` (plik `config.json` jest w `.gitignore` — Twoje tokeny nie trafią do repozytorium) i wpisz adres płytki (np. `finboard.local` lub `192.168.0.37`) oraz opcjonalnie `api_key` (jeśli płytka jest sparowana kodem PIN).
3. Zrób szybki pojedynczy test w terminalu:
   ```powershell
   python finboard_pc_agent.py --host 192.168.0.37 --once
   ```
   Program wypisze zebrany JSON i wyśle go jednorazowo do płytki.

---

## 2. Uruchomienie w tle i autostart z Windows

Uruchom PowerShell w tym katalogu (`tools/pc_monitor`):

```powershell
.\install_autostart.ps1 -BoardHost 192.168.0.37
```

Jeśli płytka ma włączone parowanie kodem PIN, podaj również token (`X-Api-Key`):

```powershell
.\install_autostart.ps1 -BoardHost 192.168.0.37 -ApiKey "TWOJ_TOKEN_32_ZNAKI"
```

Skrypt zapisze lokalny `config.json`, zarejestruje ukryte zadanie w Harmonogramie zadań Windows (`FinboardPCMonitor`, uruchamiane bez okna konsoli przez `pythonw.exe` przy każdym logowaniu) i od razu je uruchomi.

Aby wyłączyć i usunąć autostart:
```powershell
.\uninstall_autostart.ps1
```

---

## 3. Wiarygodny odczyt temperatury CPU w Windows — czy wymagany jest Administrator?

**Krótka odpowiedź: tak — do prawdziwej temperatury rdzenia/pakietu CPU w Windows potrzebny jest dostęp na poziomie sterownika jądra (ring-0), więc program odczytujący sensory musi mieć uprawnienia administratora.**

* **Co działa BEZ uprawnień administratora:** użycie CPU (%), taktowanie GHz, RAM (GB i %), sieć (↓/↑ MB/s), ping (ms) oraz pełne dane kart NVIDIA (`nvidia-smi`: użycie GPU %, temperatura GPU °C, VRAM).
* **Dlaczego temperatura CPU jest inna:** Windows nie udostępnia zwykłym aplikacjom rejestru termicznego procesora (Intel `IA32_THERM_STATUS` / AMD SMU `Tctl/Tdie`). Wbudowany interfejs ACPI (`MSAcpi_ThermalZoneTemperature`) wymaga Administratora, a na większości stacjonarnych płyt głównych (Ryzen/Intel) zwraca stałą wartość z płyty lub w ogóle nie istnieje.
* **Jak uzyskać 100% dokładną temperaturę CPU (i GPU AMD/Intel):**
  Agent sprawdza źródła automatycznie w tej kolejności (i gdy żadne nie jest dostępne, wysyła `null` → na ekranie pojawia się `--`, nigdy zmyślone `0°C`):
  1. **LibreHardwareMonitor (zalecane):** uruchom [LibreHardwareMonitor](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor) jako Administrator w tle i włącz *Options → Remote Web Server → Run* (domyślnie port `8085`). Sam agent Finboard może wtedy działać **bez** uprawnień administratora.
  2. **HWiNFO64:** uruchom HWiNFO64 w trybie *Sensors-only* i włącz *Settings → Shared Memory Support*. Agent odczytuje pamięć `Global\HWiNFO_SENS_SM2` bezpośrednio.
  3. **WMI LibreHardwareMonitor / OpenHardwareMonitor:** jeśli jeden z tych programów działa w tle, agent sam wykryje jego namespace WMI.
  4. **Fallback ACPI:** jeśli zainstalujesz agenta z flagą `.\install_autostart.ps1 -Elevated` (uruchomiony jako Administrator), spróbuje również `MSAcpi_ThermalZoneTemperature`.
