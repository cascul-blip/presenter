#pragma once

#include "filepicker.h"

class NativeFilePicker : public FilePicker {
public:
    void pick(const Request &request, Completion completion) override;
};
