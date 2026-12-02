#include "detection_observations.hpp"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "miniz.h"
#include "app_settings.hpp"
#include <cstdio>

dl::detect::Detect *get_detect_model();

namespace {
    constexpr auto port = UART_NUM_0;
    constexpr uint16_t width = 320;
    constexpr uint16_t height = 240;
    constexpr size_t image_bytes = width * height * 2;
    constexpr size_t payload_capacity = image_bytes + 1024;
    constexpr int baud = 3000000;

    bool read_bytes(uint8_t *buffer, size_t size) {
        while(size) {
            const int read = uart_read_bytes(port, buffer, size, pdMS_TO_TICKS(1500));
            if(read <= 0)
                return false;
            buffer += read;
            size -= read;
        }
        return true;
    }

    void replay(void *) {
        auto *model = get_detect_model();
        auto *pixels = static_cast<uint8_t *>(heap_caps_malloc(image_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        auto *payload = static_cast<uint8_t *>(heap_caps_malloc(payload_capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        ESP_ERROR_CHECK(model && pixels && payload ? ESP_OK : ESP_ERR_NO_MEM);
        ESP_ERROR_CHECK(uart_driver_install(port, 32768, 0, 0, nullptr, 0));
        ESP_ERROR_CHECK(uart_set_baudrate(port, baud));
        const dl::image::img_t image{pixels, width, height, dl::image::DL_IMAGE_PIX_TYPE_RGB565BE};
        static park::Counter counter;
        static tinfl_decompressor inflater;
        park::Observation observations[park::capacity];
        int detection_indices[park::capacity];
        unsigned ids[park::capacity];
        long long last_time = -1;
        char header[128];
        size_t used = 0;

        for(;;) {
            uint8_t byte;
            if(!read_bytes(&byte, 1)) {
                used = 0;
                continue;
            }
            if(byte != '\n') {
                if(used < sizeof(header) - 1)
                    header[used++] = static_cast<char>(byte);
                continue;
            }
            header[used] = 0;
            used = 0;
            if(header[0] == 'I') {
                printf("@R INFO %u %u %d %.2f\n", width, height, baud, park::settings::detection_score_threshold);
            } else if(header[0] == 'C') {
                park::Config config;
                int horizontal, reverse;
                float threshold;
                if(sscanf(header, "C %f %f %d %d %f %f %f", &config.first, &config.second, &horizontal,
                          &reverse, &config.slope, &config.slope_b, &threshold) != 7 ||
                   !(config.first >= 0 && config.first < config.second && config.second <= 1 &&
                     threshold >= .5f && threshold <= park::settings::detection_score_threshold)) {
                    printf("@R ERROR config\n");
                    continue;
                }
                config.horizontal = horizontal;
                config.reverse = reverse;
                counter.reset();
                counter.config = config;
                model->set_score_thr(threshold, 0);
                last_time = -1;
                printf("@R CONFIG\n");
            } else if(header[0] == 'F') {
                unsigned size;
                long long time;
                if(sscanf(header, "F %lld %u", &time, &size) != 2 || !size || size > payload_capacity ||
                   !read_bytes(payload, size) || time <= last_time) {
                    printf("@R ERROR frame\n");
                    continue;
                }
                size_t compressed_size = size;
                size_t decoded_size = image_bytes;
                tinfl_init(&inflater);
                const auto status = tinfl_decompress(&inflater, payload, &compressed_size, pixels, pixels,
                    &decoded_size, TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
                if(status != TINFL_STATUS_DONE || decoded_size != image_bytes || compressed_size != size) {
                    printf("@R ERROR deflate\n");
                    continue;
                }
                last_time = time;
                const auto start = esp_timer_get_time();
                auto &detections = model->run(image);
                const auto elapsed = esp_timer_get_time() - start;
                const int count = park::to_observations(detections, image, observations, detection_indices);
                const unsigned previous_sequence = counter.event_sequence;
                counter.update(observations, count, time, ids);
                printf("@R FRAME %lld %lld %u %llu %llu\n", time, static_cast<long long>(elapsed),
                       static_cast<unsigned>(detections.size()), counter.entries, counter.exits);
                for(int i = 0; i < count; ++i) {
                    const auto &obs = observations[i];
                    printf("@R BOX %u %.5f %.5f %.5f %.5f\n", ids[i], obs.x, obs.y, obs.width, obs.height);
                }
                const unsigned events = std::min(counter.event_sequence - previous_sequence, 8u);
                for(unsigned i = counter.event_sequence - events; i < counter.event_sequence; ++i) {
                    const auto &event = counter.events[i % 8];
                    if(event.code == park::ENTRY || event.code == park::EXIT)
                        printf("@R EVENT %u %d\n", event.id, event.code);
                }
                printf("@R END\n");
            }
        }
    }
}

void start_video_replay() {
    const auto task = xTaskCreatePinnedToCore(replay, "video_replay", 8192, nullptr, 2, nullptr, 1);
    ESP_ERROR_CHECK(task == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
