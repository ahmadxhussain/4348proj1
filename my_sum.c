#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <math.h>
#include <string.h>

// how to run. make, then ./my_sum n m input_file output_file, n is array size m is inputted number of processes.

// Error handling function
void errormsg(char *msg) {
    perror(msg);
    exit(1);
}

// Barrier structure for synchronization
typedef struct {
    int count;           // Number of processes that have arrived
    int total;           // Total number of processes
    int sense;           // Barrier sense (toggles between 0 and 1)
} Barrier;

// Shared memory structure
typedef struct {
    int *current_array;  // Current array pointer
    int *next_array;     // Next array pointer
    Barrier barrier;     // Barrier for synchronization
} SharedData;

// Initialize barrier
void barrier_init(Barrier *b, int num_processes) {
    b->count = 0;
    b->total = num_processes;
    b->sense = 0;
}

// Barrier wait function
void barrier_wait(Barrier *b) {
    int local_sense = b->sense;
    
    // Atomically increment count (simple approach for processes)
    b->count++;
    
    // Last process to arrive
    if (b->count == b->total) {
        b->count = 0;
        b->sense = 1 - b->sense;  // Toggle sense
    } else {
        // Wait for sense to change
        while (b->sense == local_sense) {
            usleep(100);  // Small delay to avoid busy waiting
        }
    }
}

int main(int argc, char *argv[]) {
    int n, m;
    char *input_file, *output_file;
    int segment_id;
    int *array_a, *array_b;
    SharedData *shared_data;
    FILE *fp;
    int i, round, num_rounds;
    pid_t pid;
    
    // Validate arguments
    if (argc != 5) {
        fprintf(stderr, "Usage: %s <n> <m> <input_file> <output_file>\n", argv[0]);
        fprintf(stderr, "  n: number of elements\n");
        fprintf(stderr, "  m: number of cores/processes\n");
        fprintf(stderr, "  input_file: file containing input array\n");
        fprintf(stderr, "  output_file: file for output array\n");
        exit(1);
    }
    
    // Parse arguments
    n = atoi(argv[1]);
    m = atoi(argv[2]);
    input_file = argv[3];
    output_file = argv[4];
    
    // Validate n and m
    if (n <= 0) {
        fprintf(stderr, "Error: n must be positive\n");
        exit(1);
    }
    if (m <= 0) {
        fprintf(stderr, "Error: m must be positive\n");
        exit(1);
    }
    if (m > n) {
        m = n;  // Can't have more processes than elements
    }
    
    // Calculate number of rounds
    num_rounds = (int)ceil(log2(n));
    
    // Create shared memory segment
    // Size: 2 arrays of size n + SharedData structure
    int memory_size = 2 * n * sizeof(int) + sizeof(SharedData);
    segment_id = shmget(IPC_PRIVATE, memory_size, S_IRUSR | S_IWUSR);
    
    if (segment_id < 0) {
        errormsg("Error creating shared memory segment");
    }
    
    // Attach shared memory
    char *shared_memory = (char *)shmat(segment_id, NULL, 0);
    if (shared_memory == (char *)-1) {
        errormsg("Error attaching shared memory");
    }
    
    // Setup pointers in shared memory
    shared_data = (SharedData *)shared_memory;
    array_a = (int *)(shared_memory + sizeof(SharedData));
    array_b = (int *)(shared_memory + sizeof(SharedData) + n * sizeof(int));
    
    // Read input array from file
    fp = fopen(input_file, "r");
    if (fp == NULL) {
        fprintf(stderr, "Error: Cannot open input file %s\n", input_file);
        shmdt(shared_memory);
        shmctl(segment_id, IPC_RMID, NULL);
        exit(1);
    }
    
    for (i = 0; i < n; i++) {
        if (fscanf(fp, "%d", &array_a[i]) != 1) {
            fprintf(stderr, "Error: Not enough elements in input file\n");
            fclose(fp);
            shmdt(shared_memory);
            shmctl(segment_id, IPC_RMID, NULL);
            exit(1);
        }
    }
    fclose(fp);
    
    // Initialize shared data
    shared_data->current_array = array_a;
    shared_data->next_array = array_b;
    barrier_init(&shared_data->barrier, m);
    
    // Fork worker processes
    for (i = 0; i < m; i++) {
        pid = fork();
        
        if (pid < 0) {
            errormsg("Error forking process");
        } else if (pid == 0) {
            // Child process
            int worker_id = i;
            int elements_per_worker = n / m;
            int start_idx = worker_id * elements_per_worker;
            int end_idx = (worker_id == m - 1) ? n : (worker_id + 1) * elements_per_worker;
            
            // Perform Hillis and Steele algorithm
            for (round = 1; round <= num_rounds; round++) {
                int offset = 1 << (round - 1);  // 2^(round-1)
                
                // Process elements assigned to this worker
                for (int j = start_idx; j < end_idx; j++) {
                    if (j < offset) {
                        shared_data->next_array[j] = shared_data->current_array[j];
                    } else {
                        shared_data->next_array[j] = shared_data->current_array[j] + 
                                                      shared_data->current_array[j - offset];
                    }
                }
                
                // Wait for all workers to finish this round
                barrier_wait(&shared_data->barrier);
                
                // Swap arrays for next iteration
                if (worker_id == 0) {
                    int *temp = shared_data->current_array;
                    shared_data->current_array = shared_data->next_array;
                    shared_data->next_array = temp;
                }
                
                // Wait for swap to complete
                barrier_wait(&shared_data->barrier);
            }
            
            // Detach and exit
            shmdt(shared_memory);
            exit(0);
        }
    }
    
    // Parent process waits for all children
    for (i = 0; i < m; i++) {
        wait(NULL);
    }
    
    // Write output to file
    fp = fopen(output_file, "w");
    if (fp == NULL) {
        fprintf(stderr, "Error: Cannot open output file %s\n", output_file);
        shmdt(shared_memory);
        shmctl(segment_id, IPC_RMID, NULL);
        exit(1);
    }
    
    for (i = 0; i < n; i++) {
        fprintf(fp, "%d\n", shared_data->current_array[i]);
    }
    fclose(fp);
    
    printf("Prefix sum computation completed successfully.\n");
    printf("Results written to %s\n", output_file);
    
    // Cleanup
    shmdt(shared_memory);
    shmctl(segment_id, IPC_RMID, NULL);
    
    return 0;
}