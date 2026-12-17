# ==============================================================================
# Sakarya Üniversitesi — Bilgisayar Mühendisliği Bölümü
# 2026–2027 Güz İşletim Sistemleri Dersi Projesi
# Çift Uyumlu (Linux POSIX + Windows MinGW-w64) Makefile
# ==============================================================================

CC       := gcc
CFLAGS   := -std=c11 -Wall -Wextra -Wpedantic -O2 -pthread -Isrc
LDFLAGS  := -pthread

SRC_DIR   := src
BUILD_DIR := build
CONFIG    ?= configs/ornek_pdf.cfg

# İşletim sistemi ve kabuk (Linux / Git Bash / Windows CMD-PowerShell) otomatik algılama
ifeq ($(OS),Windows_NT)
	TARGET := sim.exe
	ifdef MSYSTEM
		# Windows üzerinde Git Bash / MSYS2 ortamı
		MKDIR_P = mkdir -p "$(1)"
		RM_RF   = rm -rf "$(1)"
		RM_F    = rm -f "$(1)"
		RUN_BIN = ./$(TARGET)
	else
		# Windows CMD / PowerShell (mingw32-make) ortamı
		SHELL   := cmd.exe
		MKDIR_P = if not exist "$(subst /,\,$(patsubst %/,%,$(1)))" mkdir "$(subst /,\,$(patsubst %/,%,$(1)))"
		RM_RF   = if exist "$(subst /,\,$(patsubst %/,%,$(1)))" rmdir /S /Q "$(subst /,\,$(patsubst %/,%,$(1)))"
		RM_F    = if exist "$(subst /,\,$(1))" del /F /Q "$(subst /,\,$(1))"
		RUN_BIN = .\$(TARGET)
	endif
else
	# Linux / WSL / POSIX ortamı
	TARGET  := sim
	MKDIR_P  = mkdir -p "$(1)"
	RM_RF    = rm -rf "$(1)"
	RM_F     = rm -f "$(1)"
	RUN_BIN  = ./$(TARGET)
endif

# Tüm proje kaynak dosyaları (kişi bazlı gruplanmış)
SRCS_UTILS := $(SRC_DIR)/common/utils.c
SRCS_KISI1 := $(SRC_DIR)/buffer.c $(SRC_DIR)/producer.c $(SRC_DIR)/consumer.c
SRCS_KISI2 := $(SRC_DIR)/sync_wrapper.c $(SRC_DIR)/deadlock.c
SRCS_KISI3 := $(SRC_DIR)/config.c $(SRC_DIR)/logger.c $(SRC_DIR)/metrics.c $(SRC_DIR)/main.c

SRCS := $(SRCS_UTILS) $(SRCS_KISI1) $(SRCS_KISI2) $(SRCS_KISI3)

OBJS_UTILS := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(SRCS_UTILS))
OBJS_KISI1 := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(SRCS_KISI1))
OBJS_KISI2 := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(SRCS_KISI2))
OBJS_KISI3 := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(SRCS_KISI3))
OBJS       := $(OBJS_UTILS) $(OBJS_KISI1) $(OBJS_KISI2) $(OBJS_KISI3)

HEADERS := \
	$(SRC_DIR)/common/utils.h \
	$(SRC_DIR)/config.h \
	$(SRC_DIR)/logger.h \
	$(SRC_DIR)/metrics.h \
	$(SRC_DIR)/deadlock.h \
	$(SRC_DIR)/sync_wrapper.h \
	$(SRC_DIR)/buffer.h \
	$(SRC_DIR)/producer.h \
	$(SRC_DIR)/consumer.h

.PHONY: all clean run check-headers obj-utils obj-kisi1 obj-kisi2 obj-kisi3 help

# Varsayılan hedef: tüm modülleri derle ve çalıştırılabilir dosyayı üret
all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $(TARGET) $(LDFLAGS)
	@echo [BASARILI] Calistirilabilir dosya olusturuldu: $(TARGET)

# Genel .c -> .o derleme kuralı
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c $(HEADERS)
	@$(call MKDIR_P,$(dir $@))
	$(CC) $(CFLAGS) -c $< -o $@

# ==============================================================================
# Paralel Geliştirme (Faz 1) Bağımsız Modül Derleme Hedefleri
# ==============================================================================

# Ortak utils.c dosyasını tek başına derler
obj-utils: $(OBJS_UTILS)
	@echo [BASARILI] common/utils.o derlendi.

# Kişi 1 modüllerini (buffer, producer, consumer) bağımsız derler
obj-kisi1: $(OBJS_UTILS) $(OBJS_KISI1)
	@echo [BASARILI] Kisi 1 modulleri hatasiz derlendi.

# Kişi 2 modüllerini (sync_wrapper, deadlock) bağımsız derler
obj-kisi2: $(OBJS_UTILS) $(OBJS_KISI2)
	@echo [BASARILI] Kisi 2 modulleri hatasiz derlendi.

# Kişi 3 modüllerini (config, logger, metrics, main) bağımsız derler
obj-kisi3: $(OBJS_UTILS) $(OBJS_KISI3)
	@echo [BASARILI] Kisi 3 modulleri hatasiz derlendi.

# Tüm .h sözleşmelerinin sözdizimi ve sıfır uyarı kontrolü (Adım 1 doğrulaması)
check-headers: $(OBJS_UTILS)
	@$(call MKDIR_P,$(BUILD_DIR))
	$(CC) $(CFLAGS) -Werror -fsyntax-only -x c $(SRC_DIR)/common/utils.h
	$(CC) $(CFLAGS) -Werror -fsyntax-only -x c $(SRC_DIR)/config.h
	$(CC) $(CFLAGS) -Werror -fsyntax-only -x c $(SRC_DIR)/logger.h
	$(CC) $(CFLAGS) -Werror -fsyntax-only -x c $(SRC_DIR)/metrics.h
	$(CC) $(CFLAGS) -Werror -fsyntax-only -x c $(SRC_DIR)/deadlock.h
	$(CC) $(CFLAGS) -Werror -fsyntax-only -x c $(SRC_DIR)/sync_wrapper.h
	$(CC) $(CFLAGS) -Werror -fsyntax-only -x c $(SRC_DIR)/buffer.h
	$(CC) $(CFLAGS) -Werror -fsyntax-only -x c $(SRC_DIR)/producer.h
	$(CC) $(CFLAGS) -Werror -fsyntax-only -x c $(SRC_DIR)/consumer.h
	@echo [BASARILI] Tum 9 baslik (.h) sozlesmesi ve utils.c sifir uyariyla dogrulandi.

# Uygulamayı belirtilen yapılandırma dosyasıyla çalıştırır
run: $(TARGET)
	$(RUN_BIN) $(CONFIG)

# Derleme çıktılarını temizler
clean:
	@$(call RM_RF,$(BUILD_DIR))
	@$(call RM_F,$(TARGET))
	@echo [TEMIZLENDI] Derleme dosyalari silindi.

# Kullanılabilir hedefleri listeler
help:
	@echo Kullanilabilir Makefile hedefleri:
	@echo   make              - Tum projeyi derler ve $(TARGET) olusturur
	@echo   make check-headers- Tum .h sozlesmelerini ve utils.c dosyasini dogrular
	@echo   make obj-kisi1    - Kisi 1 modullerini bagimsiz derler
	@echo   make obj-kisi2    - Kisi 2 modullerini bagimsiz derler
	@echo   make obj-kisi3    - Kisi 3 modullerini bagimsiz derler
	@echo   make run          - Uygulamayi CONFIG=... ile calistirir
	@echo   make clean        - build/ klasorunu ve $(TARGET) dosyasini temizler
