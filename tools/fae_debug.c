/* fae_debug.c - FAE support tool: reproduce, inspect and dump a device.
 *
 * This tool bridges the customer SDK and the internal silicon model: it builds
 * traffic through ethsdk (so it sees the same offload path as a customer) and
 * then uses the internal ethsdk_debug_hw() accessor plus ethdump to print MMIO,
 * rings and statistics. Nothing here is part of the public SDK ABI.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ethsdk.h"
#include "sdk_debug.h"
#include "dump.h"
#include "debug_log.h"
#include "hw_offload.h"
#include "hw_regs.h"

#define MAX_FRAME 2048u

typedef struct {
    uint32_t frames;
    uint32_t burst;
    uint32_t queue;
    uint16_t vlan_tci;
    dbg_level level;
    int queue_set;
    int level_set;
    int vlan_set;
    int link_set;
    int link_up;
    int show_regs;
    int show_rings;
    int show_state;
    int show_link;
} options;

static void usage(const char *name)
{
    fprintf(stderr,
            "Usage: %s [options]\n"
            "  --level error|warn|info|debug|trace|off  set log filter\n"
            "  --frames N       send N frames via ethsdk_tx (doorbell per frame)\n"
            "  --burst N        submit N frames, then ring TDT once (batched TX)\n"
            "  --vlan TCI       enable VLAN insert/strip with this TCI\n"
            "  --link up|down   force the simulated PHY link state\n"
            "  --regs           dump the MMIO register file\n"
            "  --rings          dump TX and RX descriptor rings\n"
            "  --queue N        only dump RX queue N with --rings\n"
            "  --state          dump registers, rings and statistics\n"
            "  --help           show this message\n",
            name);
}

static int parse_u32(const char *text, uint32_t *out)
{
    char *end = NULL;
    unsigned long value;

    if (text == NULL || *text == '\0') {
        return -1;
    }
    value = strtoul(text, &end, 10);
    if (end == NULL || *end != '\0' || value > 0xFFFFFFFFu) {
        return -1;
    }
    *out = (uint32_t)value;
    return 0;
}

static void build_frame(uint8_t *frame, uint32_t len)
{
    uint32_t i;

    memset(frame, 0, len);
    for (i = 0u; i < 6u; ++i) {
        frame[i] = (uint8_t)(0x02u + i);
        frame[6u + i] = (uint8_t)(0x20u + i);
    }
    frame[12] = 0x08u; /* IPv4 */
    frame[13] = 0x00u;
    frame[14] = 0x45u; /* version 4, IHL 5 */
    ethsim_write_be16(frame + 16, (uint16_t)(len - 14u));
    frame[23] = 17u;  /* UDP */
    frame[26] = 192u; frame[27] = 168u; frame[28] = 0u; frame[29] = 1u;
    frame[30] = 192u; frame[31] = 168u; frame[32] = 0u; frame[33] = 2u;
    ethsim_write_be16(frame + 34, 1234u);
    ethsim_write_be16(frame + 36, 4321u);
    ethsim_write_be16(frame + 38, len - 42u);
    memcpy(frame + 42, "FAE!", 4u);
}

int main(int argc, char **argv)
{
    options opt;
    uint8_t frame[64];
    const uint32_t frame_len = (uint32_t)sizeof(frame);
    ethsdk_device *dev = NULL;
    ethsim_device *hw = NULL;
    ethsdk_config cfg;
    ethsdk_link_info link;
    uint32_t parsed;
    uint32_t i;
    int arg;
    int rc = 0;

    memset(&opt, 0, sizeof(opt));
    for (arg = 1; arg < argc; ++arg) {
        if (strcmp(argv[arg], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else if (strcmp(argv[arg], "--level") == 0 && arg + 1 < argc) {
            int level_id = dbg_level_from_string(argv[++arg]);
            if (level_id < 0) {
                fprintf(stderr, "fae_debug: unknown log level '%s'\n", argv[arg]);
                usage(argv[0]);
                return 2;
            }
            opt.level = (dbg_level)level_id;
            opt.level_set = 1;
        } else if (strcmp(argv[arg], "--frames") == 0 && arg + 1 < argc) {
            if (parse_u32(argv[++arg], &opt.frames) != 0) {
                usage(argv[0]);
                return 2;
            }
        } else if (strcmp(argv[arg], "--burst") == 0 && arg + 1 < argc) {
            if (parse_u32(argv[++arg], &opt.burst) != 0) {
                usage(argv[0]);
                return 2;
            }
        } else if (strcmp(argv[arg], "--queue") == 0 && arg + 1 < argc) {
            if (parse_u32(argv[++arg], &opt.queue) != 0) {
                usage(argv[0]);
                return 2;
            }
            opt.queue_set = 1;
            opt.show_rings = 1;
        } else if (strcmp(argv[arg], "--vlan") == 0 && arg + 1 < argc) {
            if (parse_u32(argv[++arg], &parsed) != 0 || parsed > 0xFFFFu) {
                usage(argv[0]);
                return 2;
            }
            opt.vlan_tci = (uint16_t)parsed;
            opt.vlan_set = 1;
        } else if (strcmp(argv[arg], "--link") == 0 && arg + 1 < argc) {
            ++arg;
            if (strcmp(argv[arg], "up") == 0) {
                opt.link_up = 1;
            } else if (strcmp(argv[arg], "down") == 0) {
                opt.link_up = 0;
            } else {
                usage(argv[0]);
                return 2;
            }
            opt.link_set = 1;
            opt.show_link = 1;
        } else if (strcmp(argv[arg], "--regs") == 0) {
            opt.show_regs = 1;
        } else if (strcmp(argv[arg], "--rings") == 0) {
            opt.show_rings = 1;
        } else if (strcmp(argv[arg], "--state") == 0) {
            opt.show_state = 1;
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    if (!opt.show_regs && !opt.show_rings && !opt.show_state && !opt.show_link) {
        opt.show_state = 1; /* a bare invocation still produces a support bundle */
    }
    if (frame_len < 46u) {
        return 2;
    }

    if (opt.level_set) {
        dbg_set_level(opt.level);
    } else {
        dbg_init_from_env();
    }

    if (ethsdk_default_config(&cfg) != ETHSDK_OK) {
        return 1;
    }
    cfg.loopback = 1u;
    if (opt.vlan_set) {
        cfg.vlan_insert = 1u;
        cfg.vlan_strip = 1u;
        cfg.vlan_tci = opt.vlan_tci;
    }
    if (ethsdk_init(&dev, &cfg) != ETHSDK_OK || dev == NULL) {
        fprintf(stderr, "fae_debug: ethsdk_init failed\n");
        return 1;
    }
    if (opt.link_set && ethsdk_sim_set_link(dev, opt.link_up) != ETHSDK_OK) {
        fprintf(stderr, "fae_debug: link control failed\n");
        rc = 1;
    }
    hw = ethsdk_debug_hw(dev);
    if (hw == NULL || opt.queue >= hw->queues) {
        fprintf(stderr, "fae_debug: invalid queue %u (queues=%u)\n",
                (unsigned)opt.queue, hw == NULL ? 0u : (unsigned)hw->queues);
        rc = 1;
    }
    if (rc == 0) {
        build_frame(frame, frame_len);

        for (i = 0u; i < opt.frames; ++i) {
            if (ethsdk_tx(dev, frame, frame_len) != ETHSDK_OK) {
                fprintf(stderr, "fae_debug: TX failed on frame %u\n",
                        (unsigned)i);
                rc = 1;
                break;
            }
        }
        if (rc == 0 && opt.burst > hw->tx_ring.size) {
            fprintf(stderr, "fae_debug: burst %u exceeds TX ring size %u\n",
                    (unsigned)opt.burst, (unsigned)hw->tx_ring.size);
            rc = 1;
        }
        if (rc == 0 && opt.burst > 0u) {
            /* Batched doorbell: the last submit leaves head == tail while the
             * whole ring is device-owned; this is the CASE-01 repro. */
            for (i = 0u; i < opt.burst; ++i) {
                if (ethsim_tx_send(hw, frame, frame_len) != 0) {
                    fprintf(stderr, "fae_debug: burst submit %u failed\n",
                            (unsigned)i);
                    rc = 1;
                    break;
                }
            }
            if (rc == 0) {
                ethsim_mmio_write(hw, ETH_REG_TDT, hw->tx_ring.tail);
            }
            printf("fae_debug: burst=%u tail=%u busy_after_kick=%u "
                   "tx_packets=%llu\n",
                   (unsigned)opt.burst, (unsigned)hw->tx_ring.tail,
                   (unsigned)ethsim_ring_tx_busy_count(&hw->tx_ring),
                   (unsigned long long)hw->tx_packets);
        }
    }

    if (rc == 0) {
        printf("fae_debug: log_level=%s frames=%u queues=%u\n",
               dbg_level_name(dbg_get_level()), (unsigned)opt.frames,
               (unsigned)hw->queues);
        if (opt.show_link) {
            if (ethsdk_get_link(dev, &link) == ETHSDK_OK) {
                printf("link: state=%s speed=%u full_duplex=%d\n",
                       link.state == ETHSDK_LINK_UP ? "up" : "down",
                       (unsigned)link.speed_mbps, link.full_duplex);
            }
        }
        if (opt.show_state) {
            ethsim_dump_state(hw, stdout);
        } else {
            if (opt.show_regs) {
                ethsim_dump_regs(hw, stdout);
            }
            if (opt.show_rings) {
                ethsim_dump_ring(hw, 1, 0u, stdout);
                if (opt.queue_set) {
                    ethsim_dump_ring(hw, 0, opt.queue, stdout);
                } else {
                    for (i = 0u; i < hw->queues; ++i) {
                        ethsim_dump_ring(hw, 0, i, stdout);
                    }
                }
            }
        }
    }

    ethsdk_shutdown(dev);
    return rc;
}
