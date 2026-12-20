/*
 * Christmas on Bean: a Santa hat in its drawing (main/bean.c), and the reply
 * says "a Christmas quiz" (main/bean_voice_christmas.c in place of
 * main/bean_voice.c). Both stay in the tree all year; this one line picks.
 * Set it to 0, or build with -DBEAN_CHRISTMAS=0, for everyday Bean.
 */
#pragma once

#ifndef BEAN_CHRISTMAS
#define BEAN_CHRISTMAS 1
#endif
