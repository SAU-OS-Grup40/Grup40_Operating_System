<!--
  Rapor 2. Bölüm (Kişi 2 — Adım 10). TASLAK, kaynak kodu satırı içermez.
  Şekiller: docs/parts/img/bolum2_*.png (Pillow ile çizildi; üretici betik repo
  dışında: test_kisi2/diyagram/bolum2_diyagram.py). Şekil 2.1 ve 2.2 PDF'te
  yan yana yarım genişlikte, Şekil 2.3 en çok yarım sayfa yüksekliğinde
  verilebilir; sayfa sınırı aşılırsa Şekil 2.4 çıkarılabilir.
  "Ön test" sütunları: birleştirme öncesi üç dalın kaynaklarıyla kurulan
  geçici bir derlemede (21.12.2026) gerçekten ölçülmüş 60 sn'lik değerler.
  "Resmî" sütunları: Adım 8 birleştirmesinden sonra test_kisi2/deney_calistir.sh
  çıktılarıyla doldurulacak (ADIM 8 SONRASI işaretleri). Resmî değerler
  girilince ön test sütunları silinebilir.
-->

## d. Kilitlenme (Deadlock) Tespit Yöntemi

### d.1 Kilitlenme koşulları

Kilitlenme için Coffman'ın dört koşulu aynı anda sağlanmalıdır. **Karşılıklı dışlama** her deneyde vardır: her tampon tek bir kilitle (R_A, R_B) korunur. **Tut ve bekle**, Deney 3'ün kilitlenme modunda oluşur: zincirli tüketici giriş kilidini tutarken çıkış kilidini ister. Deney 5'in normal modunda giriş kilidi önce bırakılır, bu yüzden kilit düzeyinde tut ve bekle yoktur. **Kesintisizlik** de geçerlidir: kilit sahibinden zorla alınamaz. **Döngüsel bekleme** Deney 3'te zıt kilit sırasından (A→B ve B→A), Deney 5'te ise iki tamponun birlikte dolmasından doğabilir. Deney 3 kilitlenmeyi üretip ölçmeyi amaçladığı için önleme veya kaçınma yerine **tespit ve kurtarma** yaklaşımı seçilmiştir.

### d.2 Kaynak tahsis grafiği ve bekleme grafiği

Modül, sistemin anlık durumunu bir **kaynak tahsis grafiği (RAG)** olarak tutar (Şekil 2.1). Düğümler iş parçacıkları ve kaynaklardır. Kaynaklar kilit (R_A, R_B) veya tampon (A, B) olabilir. Bir kilit ile tamponunun numarası aynı olabildiği için kaynaklar (numara, tür) çiftiyle ayırt edilir. **İstek (WAIT)** kenarı bekleyenden kilide, **tahsis (HOLD)** kenarı kilitten sahibine gider. Sarmalayıcı bu kenarları kilidin iç mutex'i altında günceller. Bu nedenle kilit kenarlarından oluşan bir döngü kesin bir kilitlenmedir.

Tampon beklemeleri de grafiğe girer. Dolu tamponu bekleyen, o tampondan tüketenlere bağlanır. Boş tamponu bekleyen ise o tampona üretenlere bağlanır. Bu beklemeler **"VEYA" türündedir**: adaylardan biri ilerlerse bekleme biter. **Bekleme grafiği (WFG)**, kilit düğümleri daraltılarak elde edilir (Şekil 2.2). T1 → T2 kenarı, T1'in T2'nin tuttuğu bir kaynağı beklediğini gösterir. Tablolar sabit boyutludur (en çok 64 iş parçacığı ve 64 kaynak), dinamik bellek kullanılmaz.

![Şekil 2.1 — AB-BA kilitlenmesinin kaynak tahsis grafiği](img/bolum2_rag_abba.png)

*Şekil 2.1 — Deney 3'teki AB-BA kilitlenmesinin RAG'ı. Kırmızı: döngüsel bekleme; gri: döngü dışındaki bloke iş parçacıkları.*

![Şekil 2.2 — Aynı durumun bekleme grafiği](img/bolum2_wfg_abba.png)

*Şekil 2.2 — Aynı durumun WFG'si ve DFS adımları.*

### d.3 İzleyici iş parçacığı ve tespit algoritması

Tespiti, iş parçacıklarından önce başlatılan bir **izleyici iş parçacığı** yapar (Şekil 2.3). İzleyici **50 ms** periyotla tarar. Her tur dört adımdan oluşur:

1. **Anlık görüntü:** Grafik tek mutex altında tutarlı biçimde okunur.
2. **Graf indirgeme:** Bloke olmayan iş parçacıkları aktif sayılır. Beklemesini aktif bir iş parçacığının giderebileceği her bloke iş parçacığı da aktif olur. Küme değişmeyene kadar tekrarlanır. Kalanlar kendiliğinden hiç uyanamaz. VEYA beklemeleri nedeniyle bu adım zorunludur.
3. **Yinelemeli DFS:** Kalan kümede beyaz/gri/siyah renklendirmeli, özyinelemesiz arama yapılır. Gri düğüme dönen geri kenar döngüsel beklemedir. Maliyet düğüm ve kenar sayısıyla doğrusaldır. Ön testlerde tüm sürecin CPU kullanımı %1,4–1,5 kalmıştır.
4. **Rapor:** Döngü `C1 -> R_B -> C3 -> R_A -> C1` biçiminde, bloke iş parçacıkları bekleme süreleriyle ve toplam çekişmeyle [KILITLENME] etiketiyle loglanır. Kilitlenme sayacı artırılır. Süren bir kilitlenme bir kez sayılır, döngü kalkınca bayrak sıfırlanır.

![Şekil 2.3 — İzleyicinin tarama döngüsü](img/bolum2_izleyici_akis.png)

*Şekil 2.3 — İzleyici döngüsü: bekle → anlık görüntü → indirgeme → DFS → rapor → isteğe bağlı kurban.*

### d.4 Tampon düzeyi döngüler

Deney 5'te döngü dolu tamponlardan oluşabilir: `C1 -> B(dolu) -> C3 -> A(dolu) -> C1`. Sinyal almış ama henüz uyanmamış bir iş parçacığı bloke görünebileceği için bu adaylar **100 ms sonra yeniden doğrulanır**. Aynı bekleme dönemleri hâlâ duruyorsa raporlanır. Döngüsel topolojide izleyici ayrıca saniyede en fazla bir "Tampon bloke analizi" satırı yazar (dolu/boş bekleyen sayısı, en uzun bekleme, kilitlenme var/yok).

### d.5 Kurban seçimi ve kurtarma

Kurtarma açıkken (`--recover`) kurban, döngüdeki kilit bekleyenleri arasından seçilir: önce **en az kilit tutan**, eşitlikte **en son beklemeye başlayan** (kaybedilen iş en az). Kurbanın kilit isteği "iptal edildi" durumuyla döner. Tüketici ilk kilidini kendisi bırakır, kurtarmayı kaydeder ve 10–34 ms rastgele geri çekilip yeniden dener. Kilit zorla alınmaz.

### d.6 Sınırlılıklar

Tampon düzeyi kilitlenmeler raporlanır ama **kurtarılmaz**, çünkü sözleşme izleyiciye tampon erişimi vermez. Aynı anda tek etkin kilitlenme izlenir. İki kilitli deneylerimizde ikinci bir bağımsız döngü oluşamaz. Tespit gecikmesi tarama periyoduyla sınırlıdır (en çok yaklaşık 50 ms, tampon döngülerinde +100 ms). Bekleme süresi bekleme bitince ölçüldüğü için kalıcı bir kilitlenmedeki bekleme CSV'ye yansımaz. Bu süre [KILITLENME] raporundan okunur.

## Deney 3 — Kilitlenme senaryosu

*Tablo 2.1 — Deney 3 kurulumu (configs/deney3_kilitlenme.cfg)*

| Parametre | Değer |
|---|---|
| Üreticiler | P1, P2 → A; P3, P4 → B; 10 ms |
| Tüketiciler | C1, C2: A>C>B (önce R_A); C3, C4: B>C>A (önce R_B); C5: A'nın saf tüketicisi; 10 ms |
| Tamponlar / süre | A[5], B[5] / t:60 |
| Kilit sırası | Zıt (A→B ve B→A), dosyada kilitlenme modu açık |
| Çalıştırmalar | Kurtarmalı (`--recover`, ana ölçüm) ve kurtarmasız |

**Beklenti.** Zincirli tüketici, 10 ms'lik turunun yarısında ilk kilidi tutup ikincisini ister. Zıt yönlü iki tüketici ilk kilitlerini aynı anda tutunca döngü kapanır, bu nedenle ilk kilitlenme ilk on milisaniyelerde beklenir. Kurtarmasız çalıştırmada tek ve kalıcı bir kilitlenme, sıfıra yakın verim beklenir. Kurtarmalı çalıştırmada her turda en çok bir kilitlenme bulunabildiği için sıklığın üst sınırı 60 000 / 50 = **dakikada 1200** kilitlenmedir.

*Tablo 2.2 — Deney 3 sonuçları (60 sn)*

| Ölçüm | Kurtarmalı: ön test | Kurtarmalı: resmî | Kurtarmasız: ön test | Kurtarmasız: resmî |
|---|---|---|---|---|
| Kilitlenme sayısı | 1184 | … <!-- ADIM 8 SONRASI: outputs/deney3.csv deadlock_count --> | 1 | … <!-- ADIM 8 SONRASI: outputs/deney3_kurtarmasiz.csv deadlock_count --> |
| Sıklık (kilitlenme/dk) | 1182,3 | … <!-- ADIM 8 SONRASI: deney3.csv deadlocks_per_min --> | 1,0 | … <!-- ADIM 8 SONRASI: deney3_kurtarmasiz.csv deadlocks_per_min --> |
| Ort. tespit süresi | 45,1 ms (39–48) | … <!-- ADIM 8 SONRASI: outputs/deney3_ek_olcumler.txt "Tespit suresi" --> | 46 ms | … <!-- ADIM 8 SONRASI: deney3_kurtarmasiz_ek_olcumler.txt "Tespit suresi" --> |
| Kurtarma sayısı | 1184 | … <!-- ADIM 8 SONRASI: deney3_ek_olcumler.txt "Kurtarma" = deney3_cikti.txt Kurtarma sütunu toplamı --> | 0 | … <!-- ADIM 8 SONRASI: deney3_kurtarmasiz_ek_olcumler.txt "Kurtarma" --> |
| Toplam verim (işlem/sn) | 30,8 | … <!-- ADIM 8 SONRASI: deney3.csv total_throughput --> | 0,07 | … <!-- ADIM 8 SONRASI: deney3_kurtarmasiz.csv total_throughput --> |
| Üretici başına ort. bloke süresi | 57,8 sn | … <!-- ADIM 8 SONRASI: deney3.csv avg_producer_wait_ms --> | ölçülemedi* | … <!-- ADIM 8 SONRASI: bloke listesinden (deney3_kurtarmasiz_cikti.txt) --> |

\* Bekleme hiç bitmediği için CSV'de 0 görünür (bkz. d.6).

**Ön test yorumu.** Sıklık (1182,3/dk) kuramsal üst sınıra çok yakındır: sistem her kurtarmadan birkaç milisaniye sonra yeniden kilitlenir. Tespit süresi (~45 ms), tarama periyodundan ilk kilidin tutulma süresinin (5 ms) çıkarılmasıyla uyumludur. Kilitlenmeler arası ortalama süre 50,7 ms olduğundan sistem zamanın yaklaşık %89'unu kilitlenmiş geçirmiştir. Kurtarma sistemi canlı tutar ama nedeni gidermez. Kalıcı çözüm tek bir kilit sırasıdır (önce R_A, sonra R_B), bu da döngüsel bekleme koşulunu kaldırır. Döngüdeki her iş parçacığı tek kilit tuttuğundan seçim eşitlik kuralıyla yapılmış, kurbanların %77'si A→B yönündeki C1 ve C2 olmuştur. Tüketilen 921 öğenin 902'sini C5 almış, zincirli tüketiciler yalnızca 19 öğe taşıyabilmiştir. P3 ve P4 sürenin yaklaşık 58,5 saniyesini dolu B'de beklemiştir. Kurtarmasız çalıştırmada kilitlenme 51. milisaniyede oluşmuş, bir kez raporlanmış ve 9 iş parçacığı süre sonuna kadar bloke kalmıştır (toplam 4 öğe). Kapanış sinyali hepsini 1 ms içinde serbest bırakmıştır.

## Deney 5 — Döngüsel tampon bağımlılığı

*Tablo 2.3 — Deney 5 kurulumu (configs/deney5_dongusel.cfg)*

| Parametre | Değer |
|---|---|
| Üreticiler | P1, P2 → A; 100 ms (yaklaşık 20 öğe/sn giriş) |
| Tüketiciler | C1, C2: A>C>B; C3–C8: B>C>A; C9, C10: A'nın saf tüketicileri; hepsi 10 ms |
| Tamponlar / süre | A[5], B[5] / t:60 |
| Mod | Normal zincirli mod (giriş kilidi bırakılıp çıkışa üretilir), kurtarma kapalı |

![Şekil 2.4 — Deney 5 tampon topolojisi](img/bolum2_deney5_topoloji.png)

*Şekil 2.4 — Deney 5'in A → B → A topolojisi ve olası tampon düzeyi kilitlenme.*

**Beklenti.** Kilit düzeyinde tut ve bekle olmadığından kilit kilitlenmesi beklenmez. Tampon düzeyi kilitlenme için A ve B'nin birlikte dolması gerekir. Oysa giriş yavaştır, tüketim kapasitesi yüksektir ve C9, C10 A'yı sürekli boşaltır. Bu yüzden tüketicilerin çoğunlukla **boş** tampon beklemesi beklenir. A'daki öğeyi dört tüketici paylaştığından öğe her ziyarette yaklaşık yarı olasılıkla çıkar ve ortalama bir A → B → A turu atar. Deney graf indirgemenin önemini de gösterir. Boş A'yı bekleyen C1, A'ya üreten C3'e; boş B'yi bekleyen C3 de C1'e bağlanır. Böylece WFG'de C1 → C3 → C1 döngüsü görünür. Uyuyan P1 ve P2 aktif sayıldığı için indirgeme bu döngüyü çözer ve yanlış alarm oluşmaz.

*Tablo 2.4 — Deney 5 sonuçları (60 sn)*

| Ölçüm | Ön test | Resmî |
|---|---|---|
| Kilitlenme sayısı / sıklık | 0 / 0 | … <!-- ADIM 8 SONRASI: outputs/deney5.csv deadlock_count, deadlocks_per_min --> |
| Tampon bloke analizi satırı | 59 (tamamı "kilitlenme yok") | … <!-- ADIM 8 SONRASI: outputs/deney5_ek_olcumler.txt --> |
| Giren / çıkan öğe | 1196 / 1195 | … <!-- ADIM 8 SONRASI: deney5_cikti.txt P1+P2 Uretim / C9+C10 Tuketim --> |
| Üretim verimi (üretici + zincirli) | 59,7 öğe/sn | … <!-- ADIM 8 SONRASI: deney5.csv produce_throughput --> |
| Tüketici başına ort. bloke süresi | 56,4 sn (boş tampon) | … <!-- ADIM 8 SONRASI: deney5.csv avg_consumer_wait_ms --> |
| En uzun tek bloke | 294,5 ms | … <!-- ADIM 8 SONRASI: deney5.csv max_thread_block_ms --> |
| Çekişme / ort. kilit bekleme | 372 / 0,13 ms | … <!-- ADIM 8 SONRASI: deney5.csv total_contention_events, avg_lock_wait_ms --> |

**Ön test yorumu.** 60 saniye boyunca kilitlenme oluşmamış, 59 analiz satırının hepsi "kilitlenme yok" demiştir. C1 ve C2'nin aktarımı (1196) giren öğe sayısına eşittir, bu da ortalama bir tur öngörüsünü doğrular. Yüksek bloke süresi kilitlenme değil **boşta bekleme**dir: sistem girişle sınırlıdır ve kilit çekişmesi düşüktür. Tespitin gerçek bir tampon döngüsünü kaçırmadığı ayrı bir entegrasyon ön testinde denetlenmiştir. Bu testte saf tüketiciler yoktu: A'yı 10 ms ile besleyen iki üretici, bir A>C>B ve bir B>C>A tüketicisi 1,5 sn çalıştı. İki tampon da doldu ve kilitlenme 100 ms doğrulamadan sonra `C1 -> B(dolu) -> C2 -> A(dolu) -> C1` olarak tam bir kez raporlandı.

**Değerlendirme.** Deney 3'te kilit döngüleri kesin olarak ve bir tarama periyodu içinde bulunur. Kurtarma sistemi canlı tutar, ancak zıt kilit sırası sürdükçe sıklığı tarama hızı belirler. Deney 5'te grafikte görünen döngüler, graf indirgeme ve 100 ms doğrulama sayesinde yanlış alarma dönüşmez.
