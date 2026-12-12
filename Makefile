CC      := gcc
CFLAGS  := -Wall -Wextra -Werror -g
LDFLAGS :=

TARGET  := vote_machine
SRCS    := main.c election.c
OBJS    := $(SRCS:.c=.o)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

%.o: %.c vote.h
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJS) $(TARGET)