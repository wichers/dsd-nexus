/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * DSD-Nexus is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * DSD-Nexus is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with DSD-Nexus; if not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file sa_threads.h
 * @brief C11 threads API for every supported platform.
 *
 * ThreadSanitizer only understands the pthread calls, so sanitizer builds
 * define SA_THREADS_OVER_PTHREADS to route the C11 API through them.
 */

#ifndef SAUTIL_SA_THREADS_H
#define SAUTIL_SA_THREADS_H

#if defined(__APPLE__) || defined(SA_THREADS_OVER_PTHREADS)
#include "c11threads.h"
#else
#include <threads.h>
#endif

#endif /* SAUTIL_SA_THREADS_H */
