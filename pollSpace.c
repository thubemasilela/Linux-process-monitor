#define _POSIX_C_SOURCE 199309L

#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <dirent.h>
#include <ctype.h>
#include <unistd.h>
#include <time.h>

#define PROC_DIR "/proc"

int is_number(const char *text){
    int i;

    for (i = 0; text[i] != '\0'; i++) {
        if (!isdigit(text[i])) {
            return 0;
        }
    }

    return 1;
}

int count_processes_from_proc(void){
    DIR *dir;
    struct dirent *entry;
    int count = 0;

    dir = opendir(PROC_DIR);

    if (dir == NULL) {
        perror("Failed to open /proc");
        return -1;
    }

    // loop through all the entries in /proc
    while ((entry = readdir(dir)) != NULL) {
        if (is_number(entry->d_name)) {    
            count++;
        }
    }

    closedir(dir);
    return count;  
}

long get_time_ns(void){
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);   

    return (ts.tv_sec * 1000000000L) + ts.tv_nsec;
}

int main(int argc, char *argv[]){
    int interval_ms = 100;
    int duration_seconds = 10;
    int elapsed_ms = 0;
    int process_count;
    long start_time;
    long end_time;
    long polling_time;

    if (argc == 3) {
        interval_ms = atoi(argv[1]);
        duration_seconds = atoi(argv[2]);
    }
    else {
        printf("Usage: %s <interval_ms> <duration_seconds>\n", argv[0]);
    }

    printf("Starting user-space polling monitor\n");
    printf("Polling interval: %d ms\n", interval_ms);
    printf("Duration: %d seconds\n\n", duration_seconds);

    while (elapsed_ms < duration_seconds * 1000) {
        start_time = get_time_ns();

        process_count = count_processes_from_proc();

        end_time = get_time_ns();

        polling_time = end_time - start_time;

        printf("process_count=%d polling_time=%ld ns\n",
               process_count,
               polling_time);

        usleep(interval_ms * 1000);  
        elapsed_ms += interval_ms;
    }

    printf("\nUser-space polling monitor finished\n");

    return 0;
}