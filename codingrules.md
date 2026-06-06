# Code Style Guidelines


## Purpose
This document outlines the coding style to maintain: Consistent modular architecture; Simple, readable code; Easy maintenance and extension


## General Principles


### Modularity
Each module has a single well-defined responsibility; Modules communicate through clean interfaces; No circular dependencies


### Simplicity
Avoid unnecessary complexity; Use data structures over branching where possible; Keep functions focused and short


### Documentation
Functions should have a comment explaining what they do and what they return; Complex logic must have inline comments explaining the approach


## Commenting Style
Use /* multi-line style */ for all comments; Maintain consistent indent alignment in multi-line comments


## File Organization
Header files (.h) contain: Public interfaces; Struct definitions; Global functions (that will be called by source files)

Source files (.c) contain: Private data structures; Implementation details


## Naming Conventions
snake_case for functions and variables; ALL_CAPS for constants; _t suffix for typedef structs


## Error Handling
Return 0 for success; Return negative values for errors; Use descriptive error codes


## Example

```c
/* Function: initialize_device
 * Purpose: Initialize output device for streaming
 * Parameters: ctx (context pointer), device (device identifier)
 * Returns: 0 on success, negative error code on failure
 */
int initialize_device(context_t *ctx, const char *device)
{
    /* Open device for write operations */
    int err = device_open(&ctx->handle, device, MODE_WRITE, 0);
    if (err < 0) {
        return -1;
    }
    return 0;
}
```

## Avoid
Unnecessary branching in favor of dispatch tables; Overly complex one-liners; Comments that repeat the code
