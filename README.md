# Grup 40 - Üretici/Tüketici ve Kilitlenme Simülasyonu

Sakarya Üniversitesi İşletim Sistemleri dersi grup projesi. Program, yapılandırma
dosyasında tanımlanan tamponlar ve iş parçacıklarıyla (pthread) üretici-tüketici
problemini çalıştırır, kilitlenmeleri (deadlock) izler ve sonunda performans
metriklerini yazdırıp CSV dosyasına ekler.

## Klasörler

- `src/` kaynak kodlar (`common/utils.c` ortak yardımcılar)
- `configs/` yapılandırma dosyaları (`ornek_pdf.cfg` ödevdeki örnek)
- `outputs/` log ve CSV çıktıları
- `docs/` rapor ve belgeler

## Derleme

### Linux

```
sudo apt install build-essential
make
./sim configs/ornek_pdf.cfg
```

### Windows

pthread gerektiği için MinGW-w64 tabanlı bir GCC gerekir (MSYS2 UCRT64 ya da
WinLibs). Eski MinGW.org (GCC 6.3) kurulumunda `pthread.h` olmadığından
`logger.c`, `metrics.c` ve `main.c` derlenmez.

MSYS2 ile:

```
pacman -S mingw-w64-ucrt-x86_64-gcc make
make
./sim.exe configs/ornek_pdf.cfg
```

CMD veya PowerShell'de `make` yerine `mingw32-make` kullanılabilir, program
`.\sim.exe configs\ornek_pdf.cfg` ile çalışır.

Diğer hedefler: `make run CONFIG=configs/dosya.cfg`, `make clean`, `make help`.
Her kişi kendi modüllerini `make obj-kisi1`, `make obj-kisi2`, `make obj-kisi3`
ile ayrı derleyebilir.

## Kullanım

```
sim [yapilandirma.cfg] [secenekler]
```

Dosya verilmezse `configs/ornek_pdf.cfg` kullanılır.

| Seçenek | Açıklama |
|---|---|
| `--deadlock-sim` | Kilitlenme deneyi: zincirli tüketiciler kilitleri ters sırada alır |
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

Süre dolunca ya da Ctrl+C'ye basılınca iş parçacıkları durdurulur. Çıkışta
terminale performans özeti basılır, aynı değerler CSV dosyasına bir satır olarak
eklenir. CSV yoksa önce başlık satırı yazılır, böylece birden fazla deney aynı
dosyada toplanabilir.

## Yapılandırma dosyası

Her satıra bir tanım yazılır. `//` sonrası yorumdur, boşluklar önemsenmez.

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

- Tampon adı köşeli parantezli kapasiteyle tanımlanır.
- `>` işaretinin hangi tarafında tampon olduğuna göre iş parçacığının üretici mi
  tüketici mi olduğu anlaşılır.
- En az 3 iş parçacığı olmalıdır.
- Süresi verilmeyen iş parçacığı için uyarı basılır ve 10 ms kullanılır (ödevdeki
  örnekte C3'ün süresi yok).
- İsteğe bağlı ayarlar: `deadlock_mode:on` (`--deadlock-sim` ile aynı) ve
  `recover:on` (`--recover` ile aynı).

Hatalı satırlarda dosya adı ve satır numarasıyla hata verilir, program çalışmaz.

## Çıktılar

- Terminal ve log dosyası: `[URETIM]`, `[TUKETIM]`, `[SENKRON]`, `[KILITLENME]`
  etiketli satırlar, başta geçen süre (saniye).
- Performans özeti: verim, ortalama bekleme, kilit bekleme, bloke süreleri, CPU
  kullanımı, çekişme ve kilitlenme sayıları; iş parçacığı ve kaynak tabloları.
- CSV sütunları: `experiment, elapsed_sec, cpu_time_ms, cpu_usage_percent,
  total_produced, total_consumed, produce_throughput, consume_throughput,
  total_throughput, avg_producer_wait_ms, avg_consumer_wait_ms, avg_lock_wait_ms,
  total_thread_block_ms, avg_thread_block_ms, max_thread_block_ms,
  total_contention_events, deadlock_count, deadlocks_per_min`

CPU kullanımı tek çekirdeğe göre hesaplanır, çok çekirdekte %100'ü geçebilir.
