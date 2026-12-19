import { createServer } from 'node:http'
import { readFile } from 'node:fs/promises'
import { parseEnv } from 'node:util'
import * as oidc from 'openid-client'
import { gateway } from './server.mjs'

export const origin = 'http://localhost:8081'
const types = { html: 'text/html', css: 'text/css', mjs: 'text/javascript', svg: 'image/svg+xml' }

// Only the application shell is needed for an identity test. No second listener or database.
export async function localAssets(url, {method}) {
  const path = new URL(url).pathname
  if (path.startsWith('/api/')) return Response.json({error:'登录测试环境未连接研究数据服务'}, {status:503})
  const file = path === '/' ? 'index.html' : path.slice(1)
  const match = /^([a-zA-Z0-9_-]+)\.(html|css|mjs|svg)$/.exec(file)
  if (!match || !['GET','HEAD'].includes(method)) return new Response(null, {status:404})
  try {
    const body = await readFile(new URL('../public/' + file, import.meta.url))
    return new Response(method === 'HEAD' ? null : body, {headers:{'Content-Type':types[match[2]]+'; charset=utf-8'}})
  } catch (error) {
    if (error.code === 'ENOENT') return new Response(null, {status:404})
    throw error
  }
}

export function devEndpoint(value) {
  const url = URL.parse(value)
  if (!url || url.protocol !== 'https:' || url.origin !== value || !url.hostname.endsWith('.logto.app') || url.port)
    throw Error('请填写 Logto Cloud 开发租户的 HTTPS 根地址，例如 https://your-tenant.logto.app')
  return url.origin
}

async function start() {
  const path = new URL('./.env.local', import.meta.url)
  let current, active, pending
  async function connect(settings) {
    const { LOGTO_ENDPOINT, LOGTO_ID, LOGTO_SECRET } = parseEnv(settings)
    if (!LOGTO_ENDPOINT || !LOGTO_ID?.trim() || !LOGTO_SECRET?.trim()) return null
    const tenant = devEndpoint(LOGTO_ENDPOINT)
    const config = await oidc.discovery(new URL(tenant+'/oidc'), LOGTO_ID, undefined, oidc.ClientSecretBasic(LOGTO_SECRET))
    return gateway(oidc, config, origin, tenant, origin, localAssets)
  }
  const setup = await readFile(new URL('./setup.html', import.meta.url))
  createServer(async (req, res) => {
    res.setHeader('Cache-Control','no-store')
    res.setHeader('X-Frame-Options','DENY')
    res.setHeader('Referrer-Policy','no-referrer')
    if (req.headers.host !== 'localhost:8081') return res.writeHead(403).end()
    try {
      const settings = await readFile(path, 'utf8').catch(error => {
        if (error.code === 'ENOENT') return ''
        throw error
      })
      if (settings !== current) {
        current = settings
        active?.close()
        active = null
        pending = connect(settings)
      }
      const handler = await pending
      if (current !== settings) return res.writeHead(503).end()
      if (!handler) {
        if (req.method !== 'GET' || req.url !== '/') return res.writeHead(401).end()
        res.setHeader('Content-Security-Policy', "default-src 'none'; style-src 'unsafe-inline'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
        return res.writeHead(200,{'Content-Type':'text/html; charset=utf-8'}).end(setup)
      }
      active = handler
      handler.emit('request',req,res)
    } catch {
      current = undefined
      res.writeHead(503,{'Content-Type':'text/plain; charset=utf-8'}).end('未能连接 Logto Cloud，请检查 .env.local 里的开发租户地址及网络，然后刷新。')
    }
  }).listen(8081,'127.0.0.1',()=>console.log('反身性研究台 · 登录测试  '+origin))
}

if (import.meta.main) await start()
