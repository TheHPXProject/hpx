..
    Copyright (c) 2026 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_iostream:

========
iostream
========

This module contains the stream framework that |hpx| uses in place of
Boost.Iostreams, in the namespace ``hpx::iostream``. ``stream`` and
``stream_buffer`` turn a device into a standard stream, and
``filtering_stream`` and ``filtering_streambuf`` pass the data through a chain
of filters on its way to or from a device. The module provides devices for
arrays, files, file descriptors and a null device, and the ``zlib`` and
``bzip2`` filters when |hpx| is configured with
``HPX_WITH_COMPRESSION_ZLIB=ON`` or ``HPX_WITH_COMPRESSION_BZIP2=ON``.

It is used, for instance, by :ref:`modules_process_local` to redirect the
standard streams of a child process (``bind_stdin``, ``bind_stdout`` and
``bind_stderr``) and by the compression parcel plugins.
