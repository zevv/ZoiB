/* JACK owns the ports and buffers. The runner owns DSP and the command loop. */
#include <ctype.h>
#include "jack_api.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio.h"

struct audio {
    struct runner *runner;
    jack_client_t *client;
    jack_port_t *ports[];
};

static void shutdown_cb(void *ctx)
{
    struct audio *a = (struct audio *)ctx;
    a->runner->disconnected.store(1);
}

static int rate_cb(jack_nframes_t rate, void *ctx)
{
    struct runner *r = ((struct audio *)ctx)->runner;
    live_rate_changed(&r->bridge, rate);
    return 0;
}

static int process_cb(jack_nframes_t frames, void *ctx)
{
    struct audio *a = (struct audio *)ctx;
    struct runner *r = a->runner;
    for (int i = 0; i < r->bridge.count; ++i) {
        if (a->ports[i]) {
            r->bridge.jacks[i].buffer = (float *)jack.port_get_buffer(a->ports[i], frames);
        }
    }
    live_process(&r->bridge, frames);
    return 0;
}

static zoib_result register_ports(struct audio *a)
{
    jack_client_t *client = a->client;
    int room = jack.port_name_size() - (int)strlen(jack.get_client_name(client)) - 1;
    const struct live_bridge *b = &a->runner->bridge;
    for (int i = 0; i < b->count; ++i) {
        const struct live_jack *j = &b->jacks[i];
        char name[128];
        const unsigned char *p = (const unsigned char *)j->name;
        if (j->role == LiveRole::Absent) {
            continue;
        }
        int in = j->role == LiveRole::AudioIn || j->role == LiveRole::CvIn;
        int audio = j->role == LiveRole::AudioIn || j->role == LiveRole::AudioOut;
        int n = snprintf(name, sizeof name, "j%d_%s_%s", i, audio ? "audio" : "cv",
                         in ? "in" : "out");
        if (n >= room) {
            fputs("error: JACK client name too long for indexed ports\n", stderr);
            return ZOIB_EINVAL;
        }
        if (p && *p && n + 1 < room && (size_t)n + 1 < sizeof name) {
            name[n++] = '_';
            while (*p && n < room - 1 && (size_t)n < sizeof name - 1) {
                name[n++] = isalnum(*p) ? (char)tolower(*p) : '_';
                ++p;
            }
            name[n] = '\0';
        }
        a->ports[i] = jack.port_register(client, name, JACK_DEFAULT_AUDIO_TYPE,
                                         in ? JackPortIsInput : JackPortIsOutput, 0);
        if (!a->ports[i]) {
            fprintf(stderr, "could not register JACK port %s\n", name);
            return ZOIB_EIO;
        }
    }
    return ZOIB_OK;
}

static zoib_result close_audio(struct runner *r)
{
    struct audio *a = (struct audio *)r->audio;
    if (jack.client_close(a->client)) {
        fputs("could not close JACK client\n", stderr);
        return ZOIB_EIO;
    }
    free(a);
    r->audio = nullptr;
    return ZOIB_OK;
}

static zoib_result open_audio(struct runner *r, const char *name)
{
    if (!jack_load()) {
        return ZOIB_ENOTSUP;
    }
    struct audio *a = (struct audio *)calloc(1, sizeof *a + r->bridge.count * sizeof *a->ports);
    if (!a) {
        perror("allocating JACK ports");
        return ZOIB_ENOMEM;
    }
    a->runner = r;
    jack_status_t status;
    jack_client_t *client = a->client = jack.client_open(name, JackNoStartServer, &status);
    if (!client) {
        fprintf(stderr, "error: cannot open JACK client (status %#x)\n", (unsigned)status);
        free(a);
        return ZOIB_EIO;
    }
    r->audio = a;
    jack.on_shutdown(client, shutdown_cb, a);
    if (jack.set_sample_rate_callback(client, rate_cb, a) ||
        jack.set_process_callback(client, process_cb, a)) {
        fputs("could not register JACK callbacks\n", stderr);
        return ZOIB_EIO;
    }
    rate_cb(jack.get_sample_rate(client), a);
    /* The runner reports unsupported rates and disconnects via the monitor. */
    if (!r->bridge.bad_rate.load() && !r->disconnected.load()) {
        zoib_result result = register_ports(a);
        if (result != ZOIB_OK) {
            return result;
        }
        if (jack.activate(client)) {
            fputs("could not activate JACK client\n", stderr);
            return ZOIB_EIO;
        }
        fprintf(stderr, "%s active\n", jack.get_client_name(client));
    }
    return ZOIB_OK;
}

const struct audio_backend jack_audio = { "jack", "JACK", open_audio, close_audio };
