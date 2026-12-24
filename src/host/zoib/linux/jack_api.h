#ifndef ZOIB_JACK_API_H
#define ZOIB_JACK_API_H

#include <jack/jack.h>
#include <jack/midiport.h>
#include <jack/ringbuffer.h>
#include <stdbool.h>

/* Use the JACK declarations for types, never for link-time references. */
#define JACK_FUNCTIONS(X) \
    X(activate) X(client_close) X(client_open) X(connect) X(free) \
    X(get_client_name) X(get_ports) X(get_sample_rate) X(last_frame_time) \
    X(midi_clear_buffer) X(midi_event_get) X(midi_event_write) \
    X(midi_get_event_count) X(midi_get_lost_event_count) X(on_shutdown) \
    X(port_by_id) X(port_by_name) X(port_connected) X(port_connected_to) \
    X(port_flags) X(port_get_buffer) X(port_name) X(port_name_size) X(port_register) \
    X(ringbuffer_create) X(ringbuffer_free) X(ringbuffer_read) \
    X(ringbuffer_write) X(ringbuffer_write_space) X(set_buffer_size_callback) \
    X(set_freewheel_callback) X(set_port_connect_callback) X(set_process_callback) \
    X(set_sample_rate_callback) X(set_xrun_callback)

struct jack_api {
#define JACK_FIELD(name) __typeof__(&jack_##name) name;
    JACK_FUNCTIONS(JACK_FIELD)
#undef JACK_FIELD
};

extern struct jack_api jack;
bool jack_load(void);

#endif
