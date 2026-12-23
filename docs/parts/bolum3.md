<!-- Raporun 3. bölümü (Kişi 3). Sayılar outputs/deney1.csv - deney5.csv dosyalarından, Deney 3 için kurtarmalı çalıştırma alındı. -->

## e. Deneyler

### e.1 Kurulum

Beş deneyin hepsi 60 saniye çalıştırılmıştır. Sayılar programın kapanırken yazdığı CSV dosyalarından alınmış, ayrıntılar için log dosyalarına bakılmıştır.

*Tablo 3.1 — Deneylerin kurulumu*

| Deney | İş parçacıkları | Tampon | Bekleme aralığı |
|---|---|---|---|
| 1 – Düşük yük | 2 üretici, 2 tüketici | A[6] | Hepsi 10 ms |
| 2 – Yüksek yük | 10 üretici, 10 tüketici | A[20] | Hepsi 10 ms |
| 3 – Kilitlenme | 4 üretici, 4 zincirli tüketici, 1 saf tüketici | A[5], B[5] | Hepsi 10 ms |
| 4 – Darboğaz | 4 üretici, 10 tüketici | A[5] | Üretici 50 ms, tüketici 10 ms |
| 5 – Döngüsel | 2 üretici, 8 zincirli tüketici, 2 saf tüketici | A[5], B[5] | Üretici 100 ms, tüketici 10 ms |

Deney 1, 2 ve 4 Windows'ta, Deney 3 ve 5 Linux'ta çalıştırılmıştır. Windows uyku süresini yaklaşık 15 ms'lik adımlara yuvarladığından 10 ms'lik bekleme aslında 15 ms, 50 ms'lik bekleme de 65 ms kadar sürmüştür. Windows'taki verimlerin beklenenden düşük çıkmasının nedeni budur.

### e.2 Deney 1 — Düşük yük

İki üretici ve iki tüketici aynı hızda çalıştığı için sistem dengelidir. 60 saniyede 8173 öğe üretilmiş, 8172 öğe tüketilmiştir. Aradaki bir öğe program kapanırken tamponda kalmıştır. Tamponda aynı anda en çok 5 öğe olmuştur, yani tampon hiç dolmamış ve üreticiler sadece kilit beklemiştir. Tüketicilerin boş tamponda geçirdiği süre toplam 11 ms kadardır. İş parçacığı başına bekleme 0,2 saniyede kaldığı için diğer deneyleri bununla karşılaştırdık.

### e.3 Deney 2 — Yüksek yük

İş parçacığı sayısı beş katına çıkınca toplam verim de yaklaşık beş katına çıkmıştır (272,0'dan 1353,5 işlem/sn'ye). Çekişme sayısı ise 5941'den 68 432'ye yükselmiştir, bu yaklaşık 11,5 kat demektir. Deney 1'de kilit alımlarının %36'sında kilit başkasındayken burada bu oran %76'dır. Bir ara R_A kilidini aynı anda 19 iş parçacığı beklemiştir, yani biri dışında hepsi sıradadır. Tampon burada da dolmamıştır, en fazla 11/20 olmuştur. Beklemenin neredeyse hepsi kilitten kaynaklanmaktadır.

### e.4 Deney 4 — Darboğaz

Dört üretici 50 ms'de bir öğe üretirse saniyede en fazla 80 öğe girer. On tüketici bundan çok daha hızlı tüketebildiği için tamponun çoğu zaman boş kalmasını ve tüketicilerin beklemesini bekliyorduk.

Sonuç da böyle çıkmıştır. Üretim 61,5 öğe/sn'de kalmış, üretilen 3698 öğenin hepsi tüketilmiştir. Her tüketici 60 saniyenin yaklaşık 54 saniyesinde boş tamponu beklemiş ve 365–376 öğe alabilmiştir. Üreticiler dolu tamponla hiç karşılaşmamıştır, ortalama beklemeleri 0,05 saniyedir. Tüketicilerin aldığı öğe sayıları birbirine yakın olduğundan aç kalan bir tüketici de yoktur. 14 iş parçacığı çalıştığı halde verim, 4 iş parçacıklı Deney 1'in yarısından azdır. Burada tüketici eklemenin faydası olmaz, verimi artırmak için üretici eklemek ya da üretim aralığını kısaltmak gerekir.

### e.5 Deney 3 ve Deney 5

Bu iki deneyin ayrıntıları d. bölümünün sonunda verilmiştir. Deney 3'te kilitler zıt sırada alındığı için 1185 kilitlenme oluşmuş ve hepsi kurtarılmıştır. Deney 5'te tamponlar arasında döngü olmasına rağmen kilitlenme görülmemiştir.

## f. Performans Değerlendirmesi

*Tablo 3.2 — Beş deneyin karşılaştırması (60 sn, Deney 3 kurtarmalı)*

| Ölçüm | Deney 1 | Deney 2 | Deney 3 | Deney 4 | Deney 5 |
|---|---|---|---|---|---|
| Üretilen / tüketilen öğe | 8173 / 8172 | 40 651 / 40 651 | 882 / 872 | 3698 / 3698 | 3591 / 3591 |
| Toplam verim (işlem/sn) | 272,0 | 1353,5 | 29,2 | 123,0 | 119,5 |
| Üretici başına ort. bekleme (sn) | 0,19 | 1,67 | 57,9 | 0,05 | <0,01 |
| Tüketici başına ort. bekleme (sn) | 0,20 | 1,74 | 39,2 | 54,1 | 56,4 |
| Olay başına ort. kilit bekleme (ms) | 0,13 | 0,49 | 53,23 | 0,08 | 0,04 |
| İş parçacığı başına ort. bloke (sn) | 0,19 | 1,70 | 47,5 | 38,6 | 47,0 |
| En uzun tek bloke (ms) | 1,0 | 4,4 | 14 702 | 316 | 301 |
| Kaynak çekişmesi | 5941 | 68 432 | 5048 | 5050 | 102 |
| CPU kullanımı (%) | 1,33 | 5,91 | 0,75 | 0,94 | 0,53 |
| Kilitlenme sayısı | 0 | 0 | 1185 | 0 | 0 |
| Kilitlenme sıklığı (/dk) | 0 | 0 | 1183,2 | 0 | 0 |

Üretici, tüketici ve iş parçacığı başına verilen süreler, 60 saniye boyunca kilitte ve tamponda beklenen toplam sürenin ortalamasıdır. CPU kullanımı tek çekirdeğe göredir.

| ![Şekil 3.1](img/bolum3_verim.png) | ![Şekil 3.2](img/bolum3_bekleme.png) |
|:---:|:---:|
| *Şekil 3.1 — Toplam verim* | *Şekil 3.2 — Üretici ve tüketicinin ortalama beklemesi* |

Şekil 3.1'de görüldüğü gibi en yüksek verim Deney 2'dedir. Deney 4 ve 5'te üreticiler yavaş olduğu için verimler birbirine yakın çıkmıştır. En düşük verim Deney 3'tedir. Aralıklar Deney 1'deki gibi 10 ms olduğu halde verim onun yaklaşık dokuzda birine düşmüştür. Şekil 3.2'de hangi tarafın beklediği görülmektedir. Deney 4 ve 5'te sadece tüketiciler uzun süre beklerken Deney 3'te iki taraf da beklemektedir. Deney 1 ve 2'de ise üretici ve tüketici beklemeleri birbirine yakındır, çünkü iki taraf aynı hızdadır.

![Şekil 3.3 — Bloke süreleri](img/bolum3_bloke.png)

*Şekil 3.3 — İş parçacıklarının bloke geçirdiği süre oranı ve en uzun tek bloke*

Bloke sürelerinde sadece ortalamaya bakmak yanıltıcı olabilir. Deney 3 ile Deney 5'te bloke oranı neredeyse aynıdır (%79,1 ve %78,3) ama sebepleri farklıdır. Deney 5'te iş parçacıkları sık sık uyanıp kısa süre çalışmaktadır ve en uzun tek bekleme 0,3 saniyedir. Deney 3'te ise en uzun bekleme 14,7 saniyedir. Bir iş parçacığının boşta mı beklediğini yoksa takılıp kaldığını mı anlamak için en uzun tek bloke süresine ve kilitlenme sayısına da bakmak gerekir. Deney 2'de bloke oranı Deney 1'in yaklaşık dokuz katıdır ama yine de %2,8 olduğu için verimi düşürmemiştir.

| ![Şekil 3.4](img/bolum3_cpu.png) | ![Şekil 3.5](img/bolum3_kilitlenme.png) |
|:---:|:---:|
| *Şekil 3.4 — CPU kullanımı* | *Şekil 3.5 — Dakikadaki kilitlenme sayısı* |

CPU kullanımı bütün deneylerde düşük çıkmıştır (Şekil 3.4). Bekleyen iş parçacıkları döngüde dönmeyip uyuduğu için işlemciyi pek kullanmaz. En yüksek değer, en çok işlem yapılan Deney 2'dedir (%5,91). Deney 4'te iş parçacıkları sürenin %64'ünde bloke olmasına rağmen CPU kullanımı %1'in altındadır. Kilitlenme sadece Deney 3'te görülmüştür (Şekil 3.5). Deney 2'de çekişme çok fazla olduğu halde kilitlenme olmamıştır, çünkü orada iş parçacıkları aynı anda tek kilit tutmaktadır. Buradan kilitlenmenin çekişme miktarına değil kilitlerin hangi sırayla alındığına bağlı olduğu anlaşılmaktadır.

Deneyler iki ayrı işletim sisteminde ve birer kez çalıştırıldığı için küçük farkları yorumlamadık, yalnızca büyük farkları dikkate aldık.

## g. Sonuç

Projede sınırlı tamponlarla çalışan çok iş parçacıklı bir üretici-tüketici programı yazılmıştır. Program kilitleri ve beklemeleri takip etmekte, ayrı bir iş parçacığı da kilitlenme olup olmadığını kontrol etmektedir. Beş deney de 60 saniye sonunda düzgün kapanmıştır.

Üretici ve tüketici hızları eşitken iş parçacığı eklemek verimi artırmıştır, fakat kilit çekişmesi verimden daha hızlı büyümüştür. Tek tamponla iş parçacığı sayısını daha da artırırsak bir yerden sonra R_A kilidinin verimi sınırlamasını bekleriz. Hızlar farklı olduğunda verimi yavaş taraf belirlemekte, hızlı taraf boşta beklemektedir. Verimi en çok düşüren durum ise kilitlerin zıt sırada alınmasıdır. Kilitlenmeyi bulup kurtarmak programın devam etmesini sağlamıştır ama asıl çözüm kilitleri her yerde aynı sırada almaktır.

Eksik kalan taraf, deneylerin aynı bilgisayarda birkaç kez tekrarlanmamış olmasıdır. İleride her deney aynı ortamda birkaç kez çalıştırılıp ortalaması alınabilir, tampon boyutunun etkisine de bakılabilir. Tampon düzeyindeki kilitlenmeler için kurtarma da henüz yoktur, bu da eklenebilir.
