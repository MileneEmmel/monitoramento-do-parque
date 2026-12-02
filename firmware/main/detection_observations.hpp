#pragma once

#include "counting_core.hpp"
#include "who_detect.hpp"

namespace park {
    inline int to_observations(const std::list<dl::detect::result_t> &detections, const dl::image::img_t &image,
                               Observation *observations, int *detection_indices) {
        if(image.width == 0 || image.height == 0)
            return 0;

        int detection_index = 0;
        int count = 0;
        for(const auto &detection : detections) {
            if(detection_index >= capacity)
                break;
            const int index = detection_index++;
            const auto &box = detection.box;
            if(box.size() < 4 || !(detection.score >= .5f && box[2] > box[0] && box[3] > box[1]))
                continue;

            observations[count] = {
                std::clamp((box[0] + box[2]) / (2.f * image.width), 0.f, 1.f),
                std::clamp((box[1] + box[3]) / (2.f * image.height), 0.f, 1.f),
                std::clamp((box[2] - box[0]) / static_cast<float>(image.width), .001f, 1.f),
                std::clamp((box[3] - box[1]) / static_cast<float>(image.height), .001f, 1.f)};
            detection_indices[count++] = index;
        }
        return count;
    }
}
