#pragma once

/**
 * cereza_sdk.hpp — Ponto de Entrada Raiz do Mini-SDK CerezaPC
 * 
 * Mini-SDK limpo em C++20 para interoperabilidade, inspeção de memória
 * e otimizações de performance em Bayonetta Origins: Cereza and the Lost Demon.
 * 
 * Organização em subpastas por domínio:
 * - core/     : Tipos primitivos, vetores SIMD, endereçamento em gmem e time-step
 * - gameplay/ : Entidades da Cereza, Cheshire, câmera isométrica e input bimanual
 * - graphics/ : Modo gráfico, resoluções e perfil Low-VRAM
 * - storage/  : Caminhos de persistência e slots de save
 */

#include "core/types.hpp"
#include "core/memory.hpp"
#include "core/time.hpp"

#include "gameplay/cereza.hpp"
#include "gameplay/cheshire.hpp"
#include "gameplay/camera.hpp"
#include "gameplay/input.hpp"

#include "graphics/render.hpp"
#include "storage/saves.hpp"
