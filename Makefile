CC = gcc
CFLAGS = -Wall -lm
TARGET = my-sum

all: $(TARGET)

$(TARGET): my_sum.c
	$(CC) -o $(TARGET) my_sum.c $(CFLAGS)

clean:
	rm -f $(TARGET)
