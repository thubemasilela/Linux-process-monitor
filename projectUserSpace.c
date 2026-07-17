#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

#define PROC_FILE "/proc/procmon"
#define DEVICE_FILE "/dev/procmonctl"
#define BUFFER_SIZE 8192

#define PROCMON_IOCTL_BASE 'p'
#define PROCMON_IOCTL_ENABLE  _IO(PROCMON_IOCTL_BASE, 1)
#define PROCMON_IOCTL_DISABLE _IO(PROCMON_IOCTL_BASE, 2)
#define PROCMON_IOCTL_CLEAR   _IO(PROCMON_IOCTL_BASE, 3)

void send_ioctl_command(unsigned long command, const char *success_message){
    int fd;

    fd = open(DEVICE_FILE, O_RDWR);

    if (fd < 0) {
        perror("Failed to open /dev/procmonctl");
        return;
    }

    if (ioctl(fd, command) < 0) {
        perror("ioctl failed");
        close(fd);
        return;
    }

    close(fd);

    printf("%s\n", success_message);
}

void enable_monitoring(void){
    send_ioctl_command(PROCMON_IOCTL_ENABLE, "Monitoring enabled");
}

void disable_monitoring(void){
    send_ioctl_command(PROCMON_IOCTL_DISABLE, "Monitoring disabled");
}

void clear_monitoring_data(void){
    send_ioctl_command(PROCMON_IOCTL_CLEAR, "Monitoring data cleared");
}

void read_monitoring_data(void){
    FILE *file = fopen(PROC_FILE, "r");
    char buffer[BUFFER_SIZE];

    if (file == NULL) {
        perror("Failed to open /proc/procmon for reading");
        return;
    }

    printf("\n--- procmon output ---\n");

    while (fgets(buffer, sizeof(buffer), file) != NULL) {
        printf("%s", buffer);
    }

    fclose(file);
}

int main(int argc, char *argv[]){
    if (argc != 2) {
        printf("Usage:\n");
        printf("  %s enable\n", argv[0]);
        printf("  %s disable\n", argv[0]);
        printf("  %s clear\n", argv[0]);
        printf("  %s read\n", argv[0]);
        return 1;
    }

    if (strcmp(argv[1], "enable") == 0) {
        enable_monitoring();
    }
    else if (strcmp(argv[1], "disable") == 0) {
        disable_monitoring();
    }
    else if (strcmp(argv[1], "clear") == 0) {
        clear_monitoring_data();
    }
    else if (strcmp(argv[1], "read") == 0) {
        read_monitoring_data();
    }
    else {
        printf("Invalid command: %s\n", argv[1]);
        return 1;
    }

    return 0;
}