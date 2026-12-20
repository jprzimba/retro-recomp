# Third-party attribution — PlayStation core

Parts of `src/core/psx/cpu/` and `src/core/psx/hardware/` were adapted from the
MIT-licensed **pctation** PlayStation emulator by VelocityRa / Nick Renieris
(https://github.com/VelocityRa/pctation). The adapted modules were restructured
into the Retro Recomp namespace and build, with dependencies (glm/gsl-lite/
spdlog/fmt) removed, and were extended with the Retro Recomp JIT, cache, disc
container, embedded release trailer, SPU baseline, host and tests.

```
MIT License

Copyright (c) 2019 Nick Renieris

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
