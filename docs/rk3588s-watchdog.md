# Аппаратный Watchdog на Firefly RK3588S

При полном зависании платы аппаратный таймер может перезагрузить её. В рабочем режиме таймер обслуживает системный менеджер systemd (PID 1). Если завис только ассистент, а systemd продолжает работать, отсчёт по-прежнему обновляется. За перезапуск аварийно завершившегося ассистента отвечает `Restart=on-failure` в службе приложения.

Проверено на **Firefly ROC-RK3588S-PC** с Ubuntu 22.04, Linux 6.1.118, systemd 249, загрузкой с eMMC через extlinux. На другой плате RK3588S сначала определите её модель, способ загрузки и активный Device Tree. Используйте DTB именно этой платы и установленного ядра. При другой разметке, подписанном образе или загрузке через FIT применяйте предусмотренную производителем процедуру изменения Device Tree.

Планируйте перерыв в работе ассистента. Заранее обеспечьте физический доступ, питание и способ вернуть исходный файл загрузки через консоль или монтирование загрузочного раздела на другом компьютере. **Не открывайте `/dev/watchdog*` для проверки**. Даже пробное открытие может запустить таймер. Не используйте для этого `echo`, `cat`, `wdctl` или второй демон.

## 1. Проверка на плате

```bash
tr -d '\0' </proc/device-tree/model && echo
uname -r
systemctl --version | head -1
findmnt -T /boot
cat /boot/extlinux/extlinux.conf
readlink -f /boot/rk-kernel.dtb
grep -E '^CONFIG_(WATCHDOG|DW_WATCHDOG)=' "/boot/config-$(uname -r)"
tr -d '\0' </proc/device-tree/watchdog@feaf0000/compatible && echo
tr -d '\0' </proc/device-tree/watchdog@feaf0000/status && echo
ls -l /sys/class/watchdog/
systemctl show -p RuntimeWatchdogUSec
sudo ls -l /proc/1/fd | grep /dev/watchdog || true
systemctl cat firefly-wdt.service
systemctl show firefly-wdt.service -p ActiveState -p UnitFileState
if test -f /usr/bin/firefly-wdt-ctl; then
    grep -nE 'set -e|R1|R2|wdt_crl|model' /usr/bin/firefly-wdt-ctl
fi
if test -e /dev/wdt_crl; then ls -l /dev/wdt_crl; fi
```

В проверенном образе включены `CONFIG_WATCHDOG=y` и `CONFIG_DW_WATCHDOG=y`. Узел `/watchdog@feaf0000` имеет тип `snps,dw-wdt`. Если уже есть устройство с драйвером `dw_wdt`, пропустите изменение DTB. Если таймер уже обслуживается, сначала установите, кто им управляет.

Пакет `firefly-wdt` версии 1.1.1 запускает `/usr/bin/firefly-wdt-ctl`. Этот скрипт ищет в модели `R1` или `R2` и работает с `/dev/wdt_crl`. На ROC-RK3588S-PC проверка модели завершается с кодом 1. Если службы нет, пропустите следующий блок. Отключайте автозапуск только при таком же несовпадении модели, отсутствии `/dev/wdt_crl` и неработающей службе. Удалять пакет не требуется.

```bash
sudo systemctl disable firefly-wdt.service
if systemctl is-failed --quiet firefly-wdt.service; then
    sudo systemctl reset-failed firefly-wdt.service
fi
systemctl show firefly-wdt.service -p ActiveState -p UnitFileState
```

## 2. Подготовка отдельного DTB на ПК

Пример рассчитан на отдельный раздел `/boot`, одну запись extlinux с `fdt /rk-kernel.dtb` и исходный узел со статусом `disabled`. При несовпадении остановитесь и проверьте разметку. Команды на ПК выполняйте в Bash с инструментами из пакета `device-tree-compiler`. Задайте переменную `BOARD` в формате `пользователь@адрес` и проверьте ключ SSH.

```bash
set -euo pipefail
: "${BOARD:?Укажите пользователя и адрес Firefly}"
umask 077
work=$(mktemp -d "$HOME/rockchip-wdt.XXXXXXXX")
cd "$work"
printf 'Сохраните исходники в %s\n' "$work"
scp "$BOARD:/boot/rk-kernel.dtb" original.dtb
scp "$BOARD:/boot/extlinux/extlinux.conf" extlinux.conf

node=/watchdog@feaf0000
test "$(fdtget -t s original.dtb / model)" = 'Firefly ROC-RK3588S-PC'
test "$(fdtget -t s original.dtb "$node" compatible)" = snps,dw-wdt
test "$(fdtget -t s original.dtb "$node" status)" = disabled
cp original.dtb rk3588s-wdt.dtb
fdtput -t s rk3588s-wdt.dtb "$node" status okay
test "$(fdtget -t s rk3588s-wdt.dtb "$node" status)" = okay
dtc -q -q -I dtb -O dts -s -o before.dts original.dtb
dtc -q -q -I dtb -O dts -s -o after.dts rk3588s-wdt.dtb
python3 - <<'PY'
from pathlib import Path
import re
before, after = [Path(f).read_text().splitlines() for f in ('before.dts', 'after.dts')]
changes = [(a.strip(), b.strip()) for a, b in zip(before, after) if a != b]
if len(before) != len(after) or changes != [('status = "disabled";', 'status = "okay";')]:
    raise SystemExit("В DTB обнаружены неожиданные изменения")
cfg = Path('extlinux.conf').read_bytes()
if len(re.findall(rb'(?im)^[ \t]*label[ \t]+', cfg)) != 1:
    raise SystemExit("Проверьте выбор записи extlinux вручную")
out, n = re.subn(rb'(?im)^([ \t]*fdt[ \t]+)/rk-kernel\.dtb$', rb'\g<1>/rk3588s-wdt.dtb', cfg)
if n != 1:
    raise SystemExit("Путь к исходному DTB не совпал")
Path('extlinux-wdt.conf').write_bytes(out)
PY
sha256sum original.dtb extlinux.conf rk3588s-wdt.dtb extlinux-wdt.conf
ssh "$BOARD" 'mkdir -m 700 "$HOME/rk3588s-wdt-stage"'
scp rk3588s-wdt.dtb extlinux-wdt.conf "$BOARD:rk3588s-wdt-stage/"
```

## 3. Загрузка с новым DTB

На плате сравните четыре SHA-256 с выводом на ПК. Первые две суммы подтверждают, что за время подготовки исходники не поменялись. Проверьте, что строка `fdt` указывает на новый файл и остальные параметры загрузки сохранены.

```bash
cd "$HOME/rk3588s-wdt-stage"
sha256sum /boot/rk-kernel.dtb /boot/extlinux/extlinux.conf rk3588s-wdt.dtb extlinux-wdt.conf
cat extlinux-wdt.conf
```

При совпадении выполните на плате. Штатный DTB и ссылка `rk-kernel.dtb` останутся на месте.

```bash
set -euo pipefail
cd "$HOME/rk3588s-wdt-stage"
cfg=/boot/extlinux/extlinux.conf
mountpoint -q /boot
test ! -e "$cfg.pre-wdt"
test ! -e /boot/rk3588s-wdt.dtb
test ! -e "$cfg.new"
sudo cp -p "$cfg" "$cfg.pre-wdt"
sudo install -m 0644 rk3588s-wdt.dtb /boot/rk3588s-wdt.dtb
sudo install -m 0644 extlinux-wdt.conf "$cfg.new"
sudo cmp "$cfg" "$cfg.pre-wdt"
sudo cmp rk3588s-wdt.dtb /boot/rk3588s-wdt.dtb
sudo cmp extlinux-wdt.conf "$cfg.new"
sync
sudo mv "$cfg.new" "$cfg"
sync
sudo systemctl reboot
```

После восстановления SSH убедитесь, что запущено нужное ядро, статус узла стал `okay`, драйвер — `dw_wdt`, а `watchdog0` относится к `feaf0000.watchdog`. Проверьте, что у устройства пока нет владельца.

```bash
uname -r
tr -d '\0' </proc/device-tree/watchdog@feaf0000/status && echo
readlink -f /sys/bus/platform/devices/feaf0000.watchdog/driver
readlink -f /sys/class/watchdog/watchdog0
ls -l /dev/watchdog /dev/watchdog0
sudo fuser -v /dev/watchdog /dev/watchdog0 || true
systemctl is-active firefly-voice-assistant.service firefly-mqtt-broker.service
```

## 4. Сначала временная настройка systemd

В примере на плате один аппаратный таймер. `/dev/watchdog` и `/dev/watchdog0` дают доступ к нему. При нескольких таймерах сначала разберитесь с выбором устройства в [настройках systemd](https://www.freedesktop.org/software/systemd/man/249/systemd-system.conf.html). Не применяйте этот пример вслепую.

Проверьте `sudo systemd-analyze cat-config systemd/system.conf`. Если уже задан иной `WatchdogDevice`, включён `RuntimeWatchdogSec` или запущен другой владелец, не продолжайте до выяснения причин. Временный файл в `/run` исчезнет при перезагрузке.

```bash
set -euo pipefail
name=70-rk3588s-watchdog.conf
test ! -e "/etc/systemd/system.conf.d/$name"
test ! -e "/run/systemd/system.conf.d/$name"
sudo mkdir -p /run/systemd/system.conf.d
printf '[Manager]\nRuntimeWatchdogSec=60s\n' | sudo tee "/run/systemd/system.conf.d/$name" >/dev/null
sudo systemctl daemon-reload
```

С этой команды начинается обслуживание аппаратного таймера. Сохраните доступ к питанию и консоли на время испытания.

## 5. Как подтвердить работу

```bash
cat /proc/sys/kernel/random/boot_id
systemctl show -p RuntimeWatchdogUSec -p RebootWatchdogUSec
sudo journalctl -b -g '[Ww]atchdog' -o short-monotonic --no-pager | grep -F 'systemd[1]:'
sudo ls -l /proc/1/fd | grep /dev/watchdog
```

У PID 1 должен быть открыт дескриптор устройства. В журнале ожидается `Synopsys DesignWare Watchdog` и фактически установленный интервал. На проверенной плате запрос 60 секунд дал **89 секунд** (`1min 29s`). Значение зависит от частоты и доступных делителей. Параметр `RebootWatchdogSec` относится к завершающей фазе штатной перезагрузки, его не меняли.

Для Linux 6.1.118 этой сборки выключен `CONFIG_WATCHDOG_SYSFS`. Если драйвер уже предоставляет файл debugfs, наблюдайте регистры только для чтения дольше полного интервала. Следующий пример рассчитан на 89 секунд. Если файла нет, не открывайте устройство вместо него. Сверьте журнал и дескриптор PID 1 повторно после полного интервала.

```bash
sudo python3 - <<'PY'
from pathlib import Path
import time

regs = Path('/sys/kernel/debug/feaf0000.watchdog/registers')
boot = Path('/proc/sys/kernel/random/boot_id')
initial = boot.read_text()
last = None
rises = 0
for n in range(25):
    if n:
        time.sleep(4)
    values = {row.split()[0]: int(row.split()[-1], 16)
              for row in regs.read_text().splitlines() if row.strip()}
    value = values['ccvr']
    if not values['cr'] & 1 or boot.read_text() != initial:
        raise SystemExit("Таймер выключен или плата перезапустилась")
    if last is not None and value > last:
        rises += 1
    print(n * 4, hex(values['cr']), value, flush=True)
    last = value
if not rises:
    raise SystemExit("Не удалось подтвердить обновление счётчика")
print("Обновлений счётчика за время наблюдения", rises)
PY
```

Младший бит `cr` показывает, что таймер включён. `ccvr` убывает и периодически увеличивается при продлении. На проверенной плате после штатной перезагрузки за 96 секунд наблюдения счётчик обновился трижды. Число обновлений зависит от момента начала проверки. Проверьте прежний `boot_id`, отсутствие ошибок записи и готовность ассистента.

Эта проверка подтверждает обслуживание аппаратного таймера. Для проверки аварийного сброса всего SoC нужен отдельный стенд с допустимой потерей данных. На работающем устройстве не останавливайте PID 1 и не прерывайте подачу сигналов таймеру.

## 6. Включение при каждой загрузке

Только после успешной проверки перенесите настройку в постоянный каталог. После перезагрузки до выполнения этого шага временный файл исчезнет. В таком случае повторите шаги 4 и 5.

```bash
set -euo pipefail
name=70-rk3588s-watchdog.conf
src=/run/systemd/system.conf.d/$name
dst=/etc/systemd/system.conf.d/$name
test -f "$src"
test ! -e "$dst"
sudo mkdir -p /etc/systemd/system.conf.d
sudo install -m 0644 "$src" "$dst"
sudo cmp "$src" "$dst"
sudo rm -- "$src"
sudo systemctl daemon-reload
sudo systemd-analyze cat-config systemd/system.conf | grep '^RuntimeWatchdogSec='
sync
```

В согласованное время выполните штатную перезагрузку командой `sudo systemctl reboot`. Повторите шаг 5 без создания временного файла. Проверьте, что `boot_id` изменился, `firefly-wdt` остаётся отключённой, а приложение и MQTT вернулись в рабочий режим. Дождитесь окончания загрузки модели.

```bash
systemctl show firefly-wdt.service -p ActiveState -p UnitFileState
systemctl is-active firefly-voice-assistant.service firefly-mqtt-broker.service
python3 - <<'PY'
import json
from urllib.request import urlopen
with urlopen("http://127.0.0.1:8080/api/status", timeout=5) as response:
    s = json.load(response)
print({k: s.get(k) for k in ('startup_phase', 'runtime_ready', 'stt_ready', 'voice', 'needs_apply')})
PY
```

Для ассистента в режиме ожидания ожидаются `ready`, `runtime_ready=true`, `stt_ready=true`, `WAITING_WAKE` и `needs_apply=false`. После проверки можно удалить с платы два загруженных файла из `~/rk3588s-wdt-stage`. Сохраните исходники на ПК и `extlinux.conf.pre-wdt` на загрузочном разделе.

**При смене ядра или прошивки** проверьте путь `fdt`. Отдельный файл не обновляется вместе с `rk-kernel.dtb`. Повторите подготовку от нового штатного DTB и сохраните новую исходную конфигурацию под отдельным именем. Не переносите DTB между платами.

## Возврат к штатной загрузке

Для исходной схемы с отключённым узлом проверьте, что файл `extlinux.conf.pre-wdt` по-прежнему соответствует установленному ядру и исходному DTB. В согласованное время верните прежнюю запись и уберите только созданную здесь настройку. Оставьте обслуживание таймера текущим PID 1 до перезагрузки. В этой версии Device Tree у `dw_wdt` нет отдельной линии `resets`, поэтому простое закрытие дескриптора не гарантирует остановки аппаратного счётчика.

```bash
set -euo pipefail
cfg=/boot/extlinux/extlinux.conf
test -s "$cfg.pre-wdt"
test -s /boot/rk-kernel.dtb
sudo cp -p "$cfg.pre-wdt" "$cfg.restore"
sudo cmp "$cfg.pre-wdt" "$cfg.restore"
sudo mv "$cfg.restore" "$cfg"
sudo rm -f /etc/systemd/system.conf.d/70-rk3588s-watchdog.conf /run/systemd/system.conf.d/70-rk3588s-watchdog.conf
sync
sudo systemctl reboot
```

Если SSH недоступен и плата не стартует, через режим восстановления смонтируйте загрузочный раздел и скопируйте `extlinux/extlinux.conf.pre-wdt` поверх `extlinux/extlinux.conf` в корне этого раздела. Если нужно, используйте сохранённый на ПК `extlinux.conf`. Уберите созданную настройку systemd из постоянной файловой системы при первом доступе. После загрузки проверьте исходный статус узла, отсутствие открытого watchdog у PID 1 и готовность приложения. Не включайте старую `firefly-wdt` на этой модели.

## Справочные материалы

- [Firefly ROC-RK3588S-PC — встроенный Watchdog и узел Device Tree](https://community.t-firefly.com/en/docs/products/motherboard/ROC-RK3588S-PC/hardware-usage/usage-watchdog)
- [Драйвер DesignWare в ядре Rockchip 6.1](https://github.com/rockchip-linux/kernel/blob/develop-6.1/drivers/watchdog/dw_wdt.c)
- [Параметры Watchdog в systemd 249](https://www.freedesktop.org/software/systemd/man/249/systemd-system.conf.html)
- [Интерфейс Linux Watchdog](https://docs.kernel.org/watchdog/watchdog-api.html)
