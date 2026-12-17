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
int main(void)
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

        return 1;
    }


    printf(
        "Helios: Xen detected\n"
    );
    xen_info();

    /*
     * Example:
     *
     * /etc/xen/myvm.cfg
     *
     * Don't start this yet unless the config
     * and VM disk actually exist.
     */

    /*
    int result = start_vm(
        "/etc/xen/myvm.cfg"
    );

    if (result != 0)
    {
        fprintf(
            stderr,
            "Helios: VM failed to start\n"
        );

        return 1;
    }
    */


    /*
     * Later this becomes your VM manager loop.
     */
    while (1)
    {
        pause();
    }


    return 0;
}