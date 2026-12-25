<!--
  Rapor 1. Bölüm (Kişi 1, Adım 9). Kaynak kodu satırı İÇERMEZ.
  Kapak + a. Giriş + b. Tasarım Yaklaşımı + c. Senkronizasyon Tasarımı.
  PDF yerleşimi (Kişi 3 için): Kapak 1. sayfa olarak ayrılır; Şekil 1.1 ve
  Şekil 1.2 yaklaşık 7–8 cm yükseklikte verilirse a–c bölümü yaklaşık 2,5
  sayfaya sığar (Kapak dahil toplam ~3,5 sayfa; 6–10 sayfa sınırına tam uyumlu).
-->

# SAKARYA ÜNİVERSİTESİ
### Bilgisayar Mühendisliği Bölümü
### 2026–2027 Güz Dönemi — İşletim Sistemleri Dersi Projesi

---

## Çoklu İş Parçacıklı Üretici–Tüketici, Senkronizasyon ve Kilitlenme Analiz Sistemi

**Teknik Proje Raporu**

| Bilgi | Ayrıntı |
|---|---|
| **Ders** | İşletim Sistemleri (2026–2027 Güz) |
| **Grup Adı** | Grup 40 |
| **Teslim Tarihi** | 27.12.2026 |
| **GitHub Deposu** | https://github.com/SAU-OS-Grup40/Grup40_Operating_System |

**Grup Üyeleri**

| Rol | Ad Soyad | Öğrenci Numarası | Sorumluluk Alanı |
|---|---|---|---|
| **Kişi 1** | Mustafa Emir Yılmaz | B251210353 | Çekirdek altyapı, tampon, üretici/tüketici, Deney 1–2 |
| **Kişi 2** | Adem Batur | B241210051 | Senkronizasyon sarmalayıcısı, kilitlenme tespiti, QA, Deney 3 & 5 |
| **Kişi 3** | Batuhan Özkan | B241210061 | Yapılandırma, loglama, metrikler, ana kontrolcü, Deney 4 & PDF |

---

## a. Giriş

Modern işletim sistemleri ve yüksek eşzamanlılık gerektiren yazılımlar; görev kuyruklama, çok aşamalı veri hatları (data pipeline), iş sıralama ve paylaşılan kaynak yönetimi gibi kritik problemleri birden fazla iş parçacığının (thread) aynı bellek alanı üzerinde eşzamanlı çalışmasıyla çözer. Ancak paylaşılan kaynaklara kontrolsüz erişim; yarış durumlarına (race condition), veri kaybına, uzun süreli bloke olmalara ve sistemin tamamen durmasına yol açan kilitlenmelere (deadlock) neden olabilir.

Bu projenin amacı, C dili ve POSIX iş parçacıkları (`pthread`) kullanılarak yapılandırılabilir bir **çoklu iş parçacıklı üretici–tüketici sistemi**, buna entegre **izlenebilir bir senkronizasyon katmanı**, gerçek zamanlı bir **kilitlenme tespit ve izleme motoru** ve kapsamlı bir **performans ölçüm altyapısı** tasarlayıp gerçekleştirmektir. Sistem; farklı tampon boyutlarını, iş parçacığı bağlantı topolojilerini (saf üretici, saf tüketici ve bir tampondan tüketip diğerine üreten zincirli veri hatları) ve milisaniye düzeyinde çalışma zamanlamalarını harici bir yapılandırma dosyasından okuyarak esnek biçimde simüle edebilmektedir.

Geliştirilen sistemin doğruluğu ve ölçeklenebilirliği; düşük yük (Deney 1), yüksek yük (Deney 2), yapay kilitlenme (Deney 3), üretici darboğazı (Deney 4) ve döngüsel tampon bağımlılığı (Deney 5) olmak üzere her biri 60 saniye süren beş farklı iş yükü altında verim (throughput), bekleme ve bloke süreleri, kaynak çekişmesi, CPU kullanımı ve kilitlenme sıklığı ölçülerek değerlendirilmiştir.

---

## b. Tasarım Yaklaşımı

### b.1 Sözleşme öncelikli modüler mimari

Proje, karmaşıklığı azaltmak ve üç kişilik geliştirme ekibinin birbirini beklemeden paralel çalışabilmesini sağlamak amacıyla **sözleşme öncelikli (header-first) modüler mimari** ile tasarlanmıştır. Sistemin tüm modülleri arasındaki veri yapıları, hata kodları ve arayüz imzaları başlık dosyalarında sabitlenmiş; her bileşen tek bir sorumluluğu üstlenecek biçimde ayrıştırılmıştır (Şekil 1.1).

![Şekil 1.1 — Modüler sistem mimarisi ve katmanlar arası etkileşim](img/bolum1_sistem_mimarisi.png)

*Şekil 1.1 — Modüler sistem mimarisi ve katmanlar arası veri/olay akışı*

*Tablo 1.1 — Sistem modülleri ve temel sorumlulukları*

| Katman | Modül | Temel Sorumluluk |
|---|---|---|
| **Yönetim** | Yapılandırma (`config`) | Tampon boyutları, süre, bağlantı topolojisi, `//` yorumları ve en az 3 iş parçacığı kuralını doğrular; tampon adlarını hızlı erişim indekslerine eşler. |
| **Yönetim** | Ana kontrolcü (`main`) | Argümanları işler, tüm modülleri doğru sırayla kurar, simülasyonu belirtilen süre boyunca yürütür, zarif kapanışı ve özet raporlamayı yönetir. |
| **Çekirdek** | Sınırlı tampon (`buffer`) | FIFO dairesel dizi üzerinde ekleme, çıkarma (silme), dolu/boş beklemesi ve kapanış uyandırmasını yönetir. |
| **Çekirdek** | Üretici ve tüketici (`producer`, `consumer`) | Yapılandırılan milisaniye aralığında tamsayı üretimi, hesaplama simülasyonu, zincirli aktarım ve Deney 3 zıt kilit sırası davranışını yürütür. |
| **Senkronizasyon** | Kilit sarmalayıcısı (`sync_wrapper`) | Monitör tabanlı izlenebilir kilitler (`R_A`, `R_B`) ile karşılıklı dışlama, çekişme sayımı, kilit loglama ve kurban iptali sağlar. |
| **İzleme / Analiz** | Kilitlenme, log ve metrik (`deadlock`, `logger`, `metrics`) | Arka planda RAG/WFG + DFS döngü taraması, zaman damgalı thread-safe log kaydı ve deney sonu performans özetini/CSV çıktısını üretir. |
| **Altyapı** | Ortak yardımcılar (`common/utils`) | İşletim sistemi farklarını soyutlayan zamanlama, yüksek çözünürlüklü monotonik saat, CPU süresi ölçümü ve güvenli bellek/metin yardımcıları sunar. |

### b.2 İş parçacığı topolojisi, taşınabilirlik ve yarış durumu önleme

Sistem üç iş parçacığı rolünü destekler: yalnızca hedef tampona tamsayı yazan **üreticiler**, yalnızca kaynak tampondan veri silip hesaplama simülasyonu yapan **saf tüketiciler** ve kaynak tampondan aldığı öğeyi işleyip başka bir tampona aktaran **zincirli tüketiciler**. Veri yarışı (data race) oluşmasını önlemek için standart küresel rastgele sayı üreteci yerine her iş parçacığına özgü yerel bir üreteç (`xorshift32`) kullanılmıştır. Uzun uyku aralıklarında (örneğin 100 ms) simülasyon bitişine hızlı tepki verebilmek amacıyla uyuma süresi 25 ms'lik kesilebilir dilimlere bölünmüş ve atomik kapanış bayrağı ile denetlenmiştir.

Çift platform uyumluluğu gereği zamanlama, monotonik süre ölçümü ve süreç CPU süresi ölçümleri ortak altyapı katmanında soyutlanmıştır: Linux (POSIX) ortamında `nanosleep`, `clock_gettime` ve `getrusage`; Windows (MinGW-w64) ortamında ise eşdeğer sistem çağrıları (`Sleep`, `QueryPerformanceCounter`, `GetProcessTimes`) kullanılır. Böylece aynı kaynak kod ve `Makefile` her iki ortamda da uyarı vermeden derlenir.

---

## c. Senkronizasyon Tasarımı

### c.1 İki katmanlı koruma ve monitör tabanlı izlenebilir kilit

Eşzamanlı üretici–tüketici yapısında hem **karşılıklı dışlama (mutual exclusion)** hem **koşul senkronizasyonu (dolu/boş beklemesi)** gereklidir. Ham bir mutex kullanıldığında kilitlenme oluştuğu anda POSIX kuralları gereği kilit başka bir iş parçacığı tarafından açılamaz; bu da kilitlenme kurtarma ve süre sonunda temiz sonlandırmayı imkânsız kılar. Bu kısıtı aşmak için iki katmanlı bir tasarım uygulanmıştır:

1. **İzlenebilir Monitör Kilidi (`SyncLock` — `R_A`, `R_B`):** Her tamponun mantıksal kilidi dahili bir mutex ve koşul değişkeni (`available_cv`) ile monitör olarak gerçeklenmiştir. Kilit meşgulse isteyen iş parçacığı CPU tüketmeden uyur, çekişme sayacı artar ve kilitlenme izleyicisine bekleme (`WAIT`) kenarı bildirilir. Kilit alındığında sahiplik (`HOLD`) kenarı, bırakıldığında ise serbest bırakma (`RELEASE`) kenarı güncellenir ve standart senkronizasyon log satırları üretilir.
2. **Dairesel Tampon Koşul Senkronizasyonu:** Her paylaşılan tampon sabit kapasiteli dairesel bir dizi (`head`, `tail`, `count`) ve iki koşul değişkeni (`not_full_cv`, `not_empty_cv`) içerir. Üretici yalnızca tamponda boş yer varken ekleme yapar; tüketici yalnızca tamponda veri varken çıkarma yapar ve okunan hücreyi sıfırlayarak tampondan siler.

![Şekil 1.2 — İki katmanlı senkronizasyon protokolü ve kilit hiyerarşisi](img/bolum1_senkronizasyon.png)

*Şekil 1.2 — Paylaşılan tamponda ekleme/çıkarma senkronizasyonu, kayıp uyandırma önleme ve modüller arası tek yönlü kilit hiyerarşisi*

### c.2 Kayıp uyandırma önleme ve tek yönlü kilit hiyerarşisi

Sınırlı tamponda en kritik eşzamanlılık riski, bir iş parçacığının kaynak kilidini tutarken uykuya yatması (iç kilitlenme) veya kilidi bıraktıktan hemen sonra uykuya geçmeden karşı taraftan gelen sinyali kaçırmasıdır (**kayıp uyandırma / lost wakeup**). Bu iki sorun Şekil 1.2'deki protokolle birlikte çözülmüştür:

- Tampon dolu veya boş bulunduğunda iş parçacığı `SyncLock` kilidini serbest bırakırken iç durum kilidini (`cond_mtx`) **elinde tutmaya devam eder**. Böylece karşı iş parçacığı `SyncLock`'u alsa dahi bekleyen iş parçacığı koşul değişkeni uykusuna atomik olarak geçmeden `cond_mtx`'e girip erken sinyal gönderemez.
- Sahte uyanmalara (spurious wakeup) ve başka bir iş parçacığının boşalan yuvayı önce doldurmasına karşı tüm koşul beklemeleri `while` döngüsü içinde yeniden doğrulanır.
- Modüller arası istenmeyen iç kilitlenmeleri önlemek için kesin bir **tek yönlü kilit hiyerarşisi** uygulanmıştır: `SyncLock → buffer.cond_mtx → SyncLock.internal_mtx → { deadlock.mtx | logger.mtx }`. Yaprak kilitler hiçbir zaman üst katmanlara geri çağrı yapmaz; üretim/tüketim logları ve metrik kayıtları ise tüm tampon kilitleri bırakıldıktan sonra işlenerek kritik bölge süresi en aza indirilir.

### c.3 Normal mod, Deney 3 kilitlenme modu ve zarif kapanış

Normal çalışma ve Deney 5'te zincirli tüketiciler önce kaynak tampondan veri alıp ilk kilidi hemen bırakır, ardından işleme süresini geçirip hedef tampona ekler; dolayısıyla iki kilit aynı anda tutulmaz. Yalnızca Deney 3'te kilitlenme modu etkinleştirildiğinde iki tamponlu tüketiciler kaynak tampon kilidini tutarken hedef tampon kilidini zıt sırada (`A→B` ve `B→A`) ister. Kurtarma (`--recover`) açıkken kurban seçilen iş parçacığı koşul değişkeniyle uyandırılır, kendi tuttuğu ilk kilidi POSIX kurallarına tam uygun biçimde kendisi bırakır ve 10–34 ms rastgele geri çekilme (backoff) yaparak canlı kilitlenmeyi (livelock) önler.

Simülasyon süresi (`t:60`) dolduğunda veya kullanıcı kesmesi (`Ctrl+C`) geldiğinde atomik durdurma bayrağı yükseltilir; ardından tüm tamponların `not_full_cv`, `not_empty_cv` ve `SyncLock` koşul değişkenlerine toplu uyandırma (broadcast) gönderilir. Böylece ister boş/dolu tamponda ister kurtarmasız kalıcı kilitlenmede bekliyor olsun, tüm iş parçacıkları birkaç milisaniye içinde güvenle sonlanır.

*Tablo 1.2 — Senkronizasyon doğruluk garantileri özeti*

| Gereksinim / Risk | Uygulanan Mekanizma | Sağlanan Garanti |
|---|---|---|
| **Karşılıklı dışlama** | Monitör tabanlı `SyncLock` + `cond_mtx` | Kritik bölgeye aynı anda yalnızca tek iş parçacığı girer. |
| **Kayıp / sahte uyandırma** | `cond_mtx` eldeyken `SyncLock` bırakma + `while` beklemesi | Sinyal kaybı olmaz; her uyanışta koşul yeniden doğrulanır. |
| **İç kilitlenme önleme** | Tek yönlü kilit hiyerarşisi (DAG) + kilit dışı metrik/log | Normal çalışma modunda sistem içi döngüsel bekleme oluşmaz. |
| **Süre bitiminde takılmama** | Atomik kapanış bayrağı + tüm koşul değişkenlerine `broadcast` | Kalıcı kilitlenme durumunda bile tüm iş parçacıkları temiz kapanır. |
