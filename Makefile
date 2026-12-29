include config.mk

SRC_DIR   = src
BUILD_DIR = build

MAIN_SRC      = main.c
LIB_SRC       = x11_backend.c json_parser.c image_cache.c gif_loader.c stb_impl.c
TEST_MAIN_SRC = tests.c

MAIN_OBJ = $(MAIN_SRC:%.c=$(BUILD_DIR)/%.o)
LIB_OBJ  = $(LIB_SRC:%.c=$(BUILD_DIR)/%.o)
TEST_OBJ = $(TEST_MAIN_SRC:%.c=$(BUILD_DIR)/%.o)
OBJ      = $(MAIN_OBJ) $(LIB_OBJ)

TEST_TARGET = $(BUILD_DIR)/test_runner

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) -o $@ $(OBJ) $(LDFLAGS)

$(TEST_TARGET): $(TEST_OBJ) $(LIB_OBJ)
	$(CC) -o $@ $(TEST_OBJ) $(LIB_OBJ) $(LDFLAGS)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c config.mk | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) $(INCS) -MMD -MP $< -o $@

# stb sources are third-party style code, so they get one extra warning suppression
$(BUILD_DIR)/stb_impl.o: $(SRC_DIR)/stb_impl.c config.mk | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) -Wno-unused-but-set-variable $(INCS) -MMD -MP $< -o $@

$(BUILD_DIR):
	mkdir -p $@

test: all $(TEST_TARGET)
	$(TEST_TARGET)
	./integration_test.sh

clean:
	rm -rf $(BUILD_DIR) $(TARGET)

install: all
	mkdir -p $(DESTDIR)$(PREFIX)/bin
	cp -f $(TARGET) $(DESTDIR)$(PREFIX)/bin
	chmod 755 $(DESTDIR)$(PREFIX)/bin/$(TARGET)
	ln -sf $(TARGET) $(DESTDIR)$(PREFIX)/bin/ueberzug
	mkdir -p $(DESTDIR)$(MANPREFIX)/man1
	cp -f $(TARGET).1 $(DESTDIR)$(MANPREFIX)/man1 2>/dev/null || true
	chmod 644 $(DESTDIR)$(MANPREFIX)/man1/$(TARGET).1 2>/dev/null || true

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/$(TARGET)
	rm -f $(DESTDIR)$(PREFIX)/bin/ueberzug
	rm -f $(DESTDIR)$(MANPREFIX)/man1/$(TARGET).1

-include $(OBJ:.o=.d) $(TEST_OBJ:.o=.d)

.PHONY: all test clean install uninstall
