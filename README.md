# Grup 40 - Üretici/Tüketici ve Kilitlenme Simülasyonu

**GitHub Deposu:** https://github.com/SAU-OS-Grup40/Grup40_Operating_System

Sakarya Üniversitesi İşletim Sistemleri dersi grup projesi. Program üretici-tüketici
problemini pthread ile çalıştırıyor. Tamponlar ve iş parçacıkları yapılandırma
dosyasından okunuyor. Çalışırken kilitlenme (deadlock) olup olmadığına bakılıyor,
süre bitince ölçümler ekrana ve CSV dosyasına yazılıyor.

## Klasörler

- `src/` kaynak kodlar
- `configs/` yapılandırma dosyaları, `ornek_pdf.cfg` ödevdeki örnek
- `outputs/` log ve CSV çıktıları
- `docs/` rapor

## Derleme

### Linux

```
sudo apt install build-essential
make
./sim configs/ornek_pdf.cfg
```

### Windows

MinGW-w64 gerekiyor (MSYS2 UCRT64 ya da WinLibs). Eski MinGW'de (GCC 6.3)
`pthread.h` olmadığı için proje derlenmiyor.

MSYS2 ile:

```
pacman -S mingw-w64-ucrt-x86_64-gcc make
make
./sim.exe configs/ornek_pdf.cfg
```

CMD ya da PowerShell'de `make` yerine `mingw32-make` yazılır, program da
`.\sim.exe configs\ornek_pdf.cfg` ile çalıştırılır.

Diğer hedefler: `make run CONFIG=configs/dosya.cfg`, `make clean`, `make help`.
Modülleri ayrı derlemek için `make obj-kisi1`, `obj-kisi2` ve `obj-kisi3` var.

## Kullanım

```
sim [yapilandirma.cfg] [secenekler]
```

Dosya yazılmazsa `configs/ornek_pdf.cfg` açılır.

| Seçenek | Açıklama |
|---|---|
| `--deadlock-sim` | Kilitlenme deneyi, zincirli tüketiciler kilitleri ters sırada alır |
| `--recover` | Kilitlenme bulununca kurban seçilip döngü kırılır |
| `--log <dosya>` | Log dosyası (varsayılan `outputs/<deney adı>_log.txt`) |
| `--csv <dosya>` | Metrik satırının ekleneceği CSV (varsayılan `outputs/metrikler.csv`) |
| `--ad <isim>` | Özette ve CSV'de görünecek deney adı (varsayılan dosya adı) |
| `--sessiz` | Üretim, tüketim ve kilit satırlarını terminale basmaz (log dosyasına yine yazılır) |
| `-h`, `--help` | Yardım |

Örnekler:

```
./sim configs/ornek_pdf.cfg
./sim configs/ornek_pdf.cfg --deadlock-sim --recover --ad deney3
./sim configs/ornek_pdf.cfg --sessiz --csv outputs/deneyler.csv
```

Program süre dolunca durur, Ctrl+C ile erken de durdurulabilir. Sonunda ekrana
özet basılır ve CSV dosyasına bir satır eklenir. Aynı CSV'ye birden fazla deney
yazılabilir.

## Yapılandırma dosyası

Her satırda bir tanım olur. `//` sonrası yorumdur, boşluklar önemli değil.

```
A[22]        // A adlı tampon, kapasite 22
B[12]
t:20         // simülasyon süresi (saniye)
P1>A         // P1, A'ya üretir
A>C1         // C1, A'dan tüketir
B>C3>A       // C3 zincirli: B'den tüketir, A'ya üretir
P1:2         // P1'in üretim süresi (ms)
C1:2         // C1'in tüketim süresi (ms)
```

Dosyada en az 3 iş parçacığı olmalı. Süresi yazılmayan iş parçacığı için uyarı
verilir ve 10 ms kullanılır (ödevdeki örnekte C3'ün süresi yok). İstenirse
`deadlock_mode:on` ve `recover:on` satırları da eklenebilir, bunlar
`--deadlock-sim` ve `--recover` ile aynı işi yapar.

Hatalı bir satır varsa satır numarası yazılır ve program başlamaz.

## Çıktılar

Log satırlarının başında geçen süre (saniye) ve olayın türü yazar: `[URETIM]`,
`[TUKETIM]`, `[SENKRON]`, `[KILITLENME]`.

Sondaki özette verim, bekleme ve bloke süreleri, CPU kullanımı, kilit çekişmesi ve
kilitlenme sayısı var. Altında her iş parçacığı ve her kilit için ayrı tablo basılır.
CPU kullanımı tek çekirdeğe göre hesaplandığı için %100'ü geçebilir.

CSV sütunları:

```
experiment, elapsed_sec, cpu_time_ms, cpu_usage_percent, total_produced,
total_consumed, produce_throughput, consume_throughput, total_throughput,
avg_producer_wait_ms, avg_consumer_wait_ms, avg_lock_wait_ms,
total_thread_block_ms, avg_thread_block_ms, max_thread_block_ms,
total_contention_events, deadlock_count, deadlocks_per_min
```
