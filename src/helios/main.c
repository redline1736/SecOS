#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <string.h>


/*
 * Check whether we are running
 * under the Xen hypervisor.
 */
int xen_running(void)
{
    FILE *file;

    file = fopen(
        "/sys/hypervisor/type",
        "r"
    );

    if (file == NULL)
    {
        return 0;
    }

    char type[32] = {0};

    if (fgets(type, sizeof(type), file) == NULL)
    {
        fclose(file);
        return 0;
    }

    fclose(file);

    if (strncmp(type, "xen", 3) == 0)
    {
        return 1;
    }

    return 0;
}

int run_xl(const char *arg1, const char *arg2)
{
    pid_t pid = fork();

    if (pid < 0)
    {
        perror("fork");
        return -1;
    }

    if (pid == 0)
    {
        if (arg2 != NULL)
        {
            execl(
                "/usr/sbin/xl",
                "xl",
                arg1,
                arg2,
                NULL
            );
        }
        else
        {
            execl(
                "/usr/sbin/xl",
                "xl",
                arg1,
                NULL
            );
        }

        perror("helios: xl");
        _exit(127);
    }

    int status;

    if (waitpid(pid, &status, 0) < 0)
    {
        perror("waitpid");
        return -1;
    }

    if (WIFEXITED(status))
        return WEXITSTATUS(status);

    return -1;
}

int xen_list(void)
{
    return run_xl("list", NULL);
}

int xen_info(void)
{
    return run_xl("info", NULL);
}

int xen_create(const char *config)
{
    return run_xl("create", config);
}

int xen_shutdown(const char *name)
{
    return run_xl("shutdown", name);
}

int xen_destroy(const char *name)
{
    return run_xl("destroy", name);
}

/*
 * Start a VM.
 */
int start_vm(const char *config)
{
    printf(
        "Helios: starting VM from %s\n",
        config
    );

    return xen_create(config);
}


/*
 * Main Helios program.
 */
int main(int argc, char *argv[])
{
    printf(
        "Helios VM Manager\n"
    );


    /*
     * Make sure Xen is actually running.
     */
    if (!xen_running())
    {
        fprintf(
            stderr,
            "Helios: Xen hypervisor is not running\n"
        );

        fprintf(
            stderr,
            "Helios must run inside Xen Dom0.\n"
        );

        return -1;
    }


    printf("Helios: Xen detected\n");
    if (argc < 2) {
        printf(
            "Usage: %s <command> [args]\n",
            argv[0]
        );
        printf(
            "Commands:\n"
            "  list          List running VMs\n"
            "  info          Show Xen info\n"
            "  create <cfg>  Create a VM from config file\n"
            "  shutdown <vm> Shutdown a VM by name\n"
            "  destroy <vm>  Destroy a VM by name\n"
        );
        return 1;
    }

    if (strcmp(argv[1], "list") == 0) {
        return xen_list();
    } else if (strcmp(argv[1], "info") == 0) {
        return xen_info();
    } else if (strcmp(argv[1], "create") == 0 && argc >= 3) {
        return xen_create(argv[2]);
    } else if (strcmp(argv[1], "shutdown") == 0 && argc >= 3) {
        return xen_shutdown(argv[2]);
    } else if (strcmp(argv[1], "destroy") == 0 && argc >= 3) {
        return xen_destroy(argv[2]);
    } else if (strcmp(argv[1], "start") == 0 && argc >= 3) {
        int result = start_vm(argv[2]);

        if (result != 0){
            fprintf(
                stderr,
                "Helios: VM failed to start\n"
            );

            return 1;
        }
    
    } else {
        fprintf(
            stderr,
            "Helios: Unknown command or missing argument: %s\n",
            argv[1]
        );
        return 1;
    }


    /*
     * Later this becomes your VM manager loop.
     */
    while (1) {
        pause();
    }


    return 0;
}