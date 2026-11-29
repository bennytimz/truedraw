# Build with the QNX SDP 8.0 toolchain: source ~/qnx800/qnxsdp-env.sh first.
CC      = qcc
CFLAGS  = -Vgcc_ntox86_64 -Wall -Wextra -Werror -O2
TARGET  = hello

$(TARGET): hello.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f $(TARGET)
.PHONY: clean
