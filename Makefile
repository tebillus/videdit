CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -O2 -g -I. -Isrc
LDFLAGS = -lraylib -lavcodec -lavformat -lavutil -lswscale -lswresample -lm -lpthread

BUILD_DIR = build
SRC = src/videdit.c src/main.c
OBJ = $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SRC))
TARGET = videdit

.PHONY: all clean

all: $(TARGET)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(TARGET): $(OBJ)
	$(CC) $(OBJ) -o $@ $(LDFLAGS)

$(BUILD_DIR)/%.o: src/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD_DIR) $(TARGET)
