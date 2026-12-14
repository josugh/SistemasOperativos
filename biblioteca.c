/* Practica SO - Modelo C (biblioteca)
 *
 * El padre crea la cola, la memoria compartida y el semaforo, y despues crea dos hijos: el Mostrador y el Deposito.
 *  - Mostrador: recibe las peticiones y se las manda al Deposito por la cola. Cuando le llega SIGUSR1 lee el ejemplar de la memoria y lo entrega.
 *  - Deposito: por cada peticion lanza 3 hilos (busqueda, extraccion y registro) que van en orden gracias a dos semaforos. 
                Al acabar escribe el ejemplar en la memoria y avisa al Mostrador con SIGUSR1.
 * Con CTRL+C cada proceso cierra lo suyo y el padre borra todo al final.
 * Compilar: gcc -Wall biblioteca.c -o biblioteca -pthread -lrt
 */

#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#include <stdbool.h>
#include <mqueue.h>
#include <string.h>
#include <sys/shm.h>
#include <sys/mman.h>
#include <fcntl.h>

#define NOMBRE_COLA     "/biblioteca_cola"
#define NOMBRE_MEMORIA  "/biblioteca_memoria"
#define NOMBRE_SEMAFORO "/biblioteca_memoria_libre"
#define MAX_MENSAJES    10
#define TAM_EJEMPLAR    16   //Para guardar cosas tipo "EJ-000"

pid_t pid_mostrador, pid_deposito;

mqd_t cola;
char *memoria;
sem_t *memoria_libre;     //Con nombre, lo usan el mostrador y el deposito
sem_t busqueda_hecha;     //Sin nombre, solo entre los hilos del deposito
sem_t extraccion_hecha;

int tiempo_aleatorio(int min, int max) {
    return rand() % (max - min + 1) + min;
}

//Lo llama el padre antes de los fork, asi los hijos ya lo tienen abierto
void crear_recursos(void) {
    //Por si se quedo algo de una ejecucion anterior
    mq_unlink(NOMBRE_COLA);
    shm_unlink(NOMBRE_MEMORIA);
    sem_unlink(NOMBRE_SEMAFORO);

    //Cola de mensajes, 10 huecos como pide el enunciado
    struct mq_attr attr;
    attr.mq_flags = 0;
    attr.mq_maxmsg = MAX_MENSAJES;
    attr.mq_msgsize = TAM_EJEMPLAR;
    attr.mq_curmsgs = 0;
    cola = mq_open(NOMBRE_COLA, O_RDWR | O_CREAT, 0644, &attr);
    if (cola == (mqd_t)-1) {
        perror("mq_open");
        exit(1);
    }

    //Memoria compartida donde el deposito deja el ejemplar preparado
    int shm_fd = shm_open(NOMBRE_MEMORIA, O_CREAT | O_RDWR, 0666);
    if (shm_fd == -1) {
        perror("shm_open");
        exit(1);
    }
    if (ftruncate(shm_fd, TAM_EJEMPLAR) == -1) {
        perror("ftruncate");
        exit(1);
    }
    memoria = mmap(0, TAM_EJEMPLAR, PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
    if (memoria == MAP_FAILED) {
        perror("mmap");
        exit(1);
    }
    close(shm_fd);

    //Empieza a 1 porque al principio la memoria esta libre
    memoria_libre = sem_open(NOMBRE_SEMAFORO, O_CREAT, 0666, 1);
    if (memoria_libre == SEM_FAILED) {
        perror("sem_open");
        exit(1);
    }
}

void cerrar_recursos(void) {
    mq_close(cola);
    munmap(memoria, TAM_EJEMPLAR);
    sem_close(memoria_libre);
}

//SIGUSR1 en el mostrador: el deposito ya ha dejado el ejemplar en memoria
void entregar_ejemplar(int sig) {
    signal(SIGUSR1, entregar_ejemplar);   // volvemos a capturarla
    printf("[Proceso Mostrador] Ejemplar %s listo. Entregado al usuario.\n", memoria);
    sem_post(memoria_libre);              // ya se puede escribir el siguiente
}

//CTRL+C en el mostrador
void fin_mostrador(int sig) {
    signal(SIGUSR1, SIG_IGN);   // ya no vamos a entregar nada mas
    printf("[Proceso Mostrador] CTRL+C recibido. Cerrando el mostrador...\n");
    cerrar_recursos();
    exit(0);
}

//CTRL+C en el deposito
void fin_deposito(int sig) {
    printf("[Proceso Depósito] CTRL+C recibido. Cerrando el depósito...\n");
    sem_destroy(&busqueda_hecha);
    sem_destroy(&extraccion_hecha);
    cerrar_recursos();
    exit(0);
}

//CTRL+C en el padre: no se sale, tiene que esperar a los hijos para poder borrar la cola, la memoria y el semaforo
void fin_padre(int sig) {
    signal(SIGINT, fin_padre);
    printf("[Proceso Padre] CTRL+C recibido. Esperando a que terminen mis hijos...\n");
}

void* busqueda(void* arg) {
    printf("[Hilo Búsqueda] Comienzo mi ejecución...\n");

    printf("[Hilo Búsqueda] Buscando ejemplar %s...\n", (char *)arg);
    sleep(tiempo_aleatorio(1, 3));
    printf("[Hilo Búsqueda] Ejemplar %s localizado. Enviando a extracción...\n", (char *)arg);

    sem_post(&busqueda_hecha);
    pthread_exit(NULL);
}

void* extraccion(void* arg) {
    printf("[Hilo Extracción] Comienzo mi ejecución...\n");
    sem_wait(&busqueda_hecha);

    printf("[Hilo Extracción] Extrayendo ejemplar %s de la estantería...\n", (char *)arg);
    sleep(tiempo_aleatorio(2, 4));
    printf("[Hilo Extracción] Ejemplar %s extraído. Enviando a registro...\n", (char *)arg);

    sem_post(&extraccion_hecha);
    pthread_exit(NULL);
}

void* registro(void* arg) {
    printf("[Hilo Registro] Comienzo mi ejecución...\n");
    sem_wait(&extraccion_hecha);

    printf("[Hilo Registro] Registrando préstamo del ejemplar %s...\n", (char *)arg);
    sleep(tiempo_aleatorio(1, 2));
    printf("[Hilo Registro] Préstamo del ejemplar %s registrado. Notificando al mostrador...\n", (char *)arg);

    pthread_exit(NULL);
}

int main(int argc, char* argv[]) {

    crear_recursos();
    signal(SIGUSR1, entregar_ejemplar);

    pid_mostrador = fork();

    if (pid_mostrador != 0) {
        pid_deposito = fork();
        if (pid_deposito != 0) {
            //Proceso padre
            signal(SIGINT, fin_padre);

            printf("[Proceso Padre] Esperando a que terminen mis hijos...\n");
            int hijos = 2;
            while (hijos > 0) {
                if (wait(NULL) > 0) hijos--;
            }

            cerrar_recursos();
            mq_unlink(NOMBRE_COLA);
            shm_unlink(NOMBRE_MEMORIA);
            sem_unlink(NOMBRE_SEMAFORO);
            printf("[Proceso Padre] Cola, memoria compartida y semáforo eliminados.\n");

            printf("[Proceso Padre] Ejecución finalizada.\n");
        } else {
            //Proceso Depósito
            signal(SIGINT, fin_deposito);
            printf("[Proceso Depósito] Comienzo mi ejecución...\n");
            srand(getpid());
            sem_init(&busqueda_hecha, 0, 0);
            sem_init(&extraccion_hecha, 0, 0);
            char ejemplar[TAM_EJEMPLAR];

            while(1) {
                mq_receive(cola, ejemplar, TAM_EJEMPLAR, NULL);
                printf("[Proceso Depósito] Recibida solicitud del ejemplar %s. Lanzando hilos...\n", ejemplar);

                pthread_t h1, h2, h3;
                pthread_create(&h1, NULL, busqueda, ejemplar);
                pthread_create(&h2, NULL, extraccion, ejemplar);
                pthread_create(&h3, NULL, registro, ejemplar);
                pthread_join(h1, NULL);
                pthread_join(h2, NULL);
                pthread_join(h3, NULL);

                sem_wait(memoria_libre);
                strcpy(memoria, ejemplar);
                printf("[Proceso Depósito] Ejemplar %s preparado. Avisando al mostrador...\n", ejemplar);
                kill(pid_mostrador, SIGUSR1);
            }
        }
    } else {
        //Proceso Mostrador
        signal(SIGINT, fin_mostrador);
        printf("[Proceso Mostrador] Comienzo mi ejecución...\n");
        srand(getpid());
        int num_solicitud = 0;
        char ejemplar[TAM_EJEMPLAR];

        while (1) {

            sleep(tiempo_aleatorio(3, 8));
            printf("[Proceso Mostrador] Recibida solicitud de préstamo nº %d. Enviando al depósito...\n", num_solicitud);

            //Miramos cuantos mensajes hay para avisar si la cola esta llena
            struct mq_attr estado;
            mq_getattr(cola, &estado);
            if (estado.mq_curmsgs == MAX_MENSAJES)
                printf("[Proceso Mostrador] Cola llena: el usuario espera un hueco...\n");

            //Si la cola esta llena el mq_send se queda bloqueado hasta que haya sitio
            sprintf(ejemplar, "EJ-%03d", num_solicitud);
            mq_send(cola, ejemplar, strlen(ejemplar) + 1, 0);

            num_solicitud++;

        }
    }

    exit(0);
}